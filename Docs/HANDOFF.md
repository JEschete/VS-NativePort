# Current Handoff

## Current work

`main` revision `f30afb876`: [shared UI](https://github.com/JEschete/VS-NativePort/issues/636)
is in progress. Native field draws cover the [HUD, floating labels and actor markers](https://github.com/JEschete/VS-NativePort/issues/636#issuecomment-8160832046),
[targeting](https://github.com/JEschete/VS-NativePort/issues/636#issuecomment-8161532920),
[minimap](https://github.com/JEschete/VS-NativePort/issues/636#issuecomment-8162352741),
[area geometry and feedback](https://github.com/JEschete/VS-NativePort/issues/636#issuecomment-8163358464)
and [retained menu backgrounds, scrolling edges and preview shading](https://github.com/JEschete/VS-NativePort/issues/636#issuecomment-8165482675).

## Next step

Continue [EC-01](plan/EC_REGISTER.md#ec-01-gpu-packet-interpreter-and-page-image-renderer)
with Status model fades, limbs and vitals. Migrate the remaining menus,
prompts, fonts, text boxes, results and file screens before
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
