# Current Handoff

## Current work

`main` at `fb65555ab`: [ordered field item text](https://github.com/JEschete/VS-NativePort/issues/648#issuecomment-8110365595)
is live in Desktop and Combat Lab. [Controller comparisons and the authored workshop route](https://github.com/JEschete/VS-NativePort/issues/648#issuecomment-8110419918)
cover catalog labels, inline item names and help on native GPU targets. The remaining
software layers are inputs, not a destination for those glyphs. Keep the drawing and displayed
buffers separate; a topmost text pass changes cursor and icon ordering.

The [item authoring contract](pipeline/ITEM_DEFINITIONS.md) covers action, text, appearance and
recipe identity. See [acquisition, use and combat](https://github.com/JEschete/VS-NativePort/issues/648#issuecomment-8100506729),
[post-combat save, reload and original-card refusal](https://github.com/JEschete/VS-NativePort/issues/648#issuecomment-8100661342),
[workshop definitions](https://github.com/JEschete/VS-NativePort/issues/648#issuecomment-8099857390),
[cold read](https://github.com/JEschete/VS-NativePort/issues/648#issuecomment-8102703998),
[equipment inspection](https://github.com/JEschete/VS-NativePort/issues/648#issuecomment-8109146080)
and [appearance retirement](https://github.com/JEschete/VS-NativePort/issues/648#issuecomment-8109376636).
Native saves are the live path. The original card writer is a separate export boundary.

## Next step

After the [#648 package gate](https://github.com/JEschete/VS-NativePort/issues/648),
[#500](https://github.com/JEschete/VS-NativePort/issues/500) is next in the
[#217 roadmap](https://github.com/JEschete/VS-NativePort/issues/217). Start with the live
readers of the converted notification subjects, not another string extraction. Keep the
[#520 authoring checks](https://github.com/JEschete/VS-NativePort/issues/520) with each conversion.

## Open limits

- This is not general renderer retirement. [EC-01](plan/EC_REGISTER.md#ec-01-gpu-packet-interpreter-and-page-image-renderer)
  assigns the remaining UI to #636, frame integration to #637, model draws to #638 and framebuffer
  effects to #639. The mixed adapter observes the old walk; it is not a dependency of `NativeRenderer`.
- Shared equipment templates, player-assigned names and registered original-only outputs are not
  catalog labels. [Battle notices](https://github.com/JEschete/VS-NativePort/issues/500#issuecomment-8104910233)
  have editable pages; live notifications still use [bounded subjects](https://github.com/JEschete/VS-NativePort/issues/660#issuecomment-8104601631).
  Resolve the [remaining battle strings](https://github.com/JEschete/VS-NativePort/issues/500#issuecomment-8102973788)
  before dropping module tables. The framebuffer transition ramp G00153 is separate.
- For older extractions, run `VS.Extract compact-font <datadir>` and `VS.Extract variable-font <datadir>`
  after `system-images`. Upgrade `save-screen` without `--force`; `file-fonts` supplies Title and Data.
  Preserve the [gameplay clock update](https://github.com/JEschete/VS-NativePort/issues/658).
- The targeting volume refuses combined weapon extents above 255 rather than wrapping them.
