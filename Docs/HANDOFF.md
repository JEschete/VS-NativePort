# Current Handoff

## Current work

`main` revision `7f7f77c8a`: [shared UI](https://github.com/JEschete/VS-NativePort/issues/636)
is in progress. Native field draws cover the [HUD, floating labels and actor markers](https://github.com/JEschete/VS-NativePort/issues/636#issuecomment-8160832046),
[targeting](https://github.com/JEschete/VS-NativePort/issues/636#issuecomment-8161532920),
[minimap](https://github.com/JEschete/VS-NativePort/issues/636#issuecomment-8162352741),
[area geometry and feedback](https://github.com/JEschete/VS-NativePort/issues/636#issuecomment-8163358464),
[retained menu backgrounds, scrolling edges and preview shading](https://github.com/JEschete/VS-NativePort/issues/636#issuecomment-8165482675),
[Status model fades, limb overlays and vitals](https://github.com/JEschete/VS-NativePort/issues/636#issuecomment-8166629558),
[Warlock ranks](https://github.com/JEschete/VS-NativePort/issues/702#issuecomment-8167087689),
[common menu rows, prompts, tabs and quantities](https://github.com/JEschete/VS-NativePort/issues/636#issuecomment-8168303442)
and [equipment stat pages and comparisons](https://github.com/JEschete/VS-NativePort/issues/636#issuecomment-8168990040).

## Next step

Continue [EC-01](plan/EC_REGISTER.md#ec-01-gpu-packet-interpreter-and-page-image-renderer)
with the Rename keyboard and Score presentation. Migrate the remaining
menus, fonts, text boxes, results and file screens before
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
