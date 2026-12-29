# Current Handoff

## Current state

`main` native revision `dc2db6254bc2345e94c689e2fffabc24ea1fde87`:
[EC-01 acceptance](https://github.com/JEschete/VS-NativePort/issues/637#issuecomment-8180514193).
Desktop and Combat Lab use [native frames and targets](plan/SYSTEMS.md#62-graphics-enginerender).
The page renderer and packet interpreter are test-only. Keep all four comparison
files registered and both shipping dependency graphs clear of them.
[Continue releases outgoing owners](https://github.com/JEschete/VS-NativePort/issues/712#issuecomment-8179455658)
before restoring BATTLE globals.

## Next step

No EC-01 migration remains. The separate [ending animation investigation](https://github.com/JEschete/VS-NativePort/issues/725#issuecomment-8179967553)
needs a story-aligned comparison of the event request and model binding.
Keep the bounds check; the assisted clear-save route is not full-story evidence.

## Open limits

- [MAP073](https://github.com/JEschete/VS-NativePort/issues/635#issuecomment-8147441992)
  has uncovered source material references. Never sample stale zone or package images.
- [Transitive tidy findings](https://github.com/JEschete/VS-NativePort/issues/689)
  remain separate. No Phase 2 presentation options are enabled.
- Existing roots need the [interface artwork upgrade](pipeline/TITLE_ART.md#upgrading-interface-artwork).
  The [module inventory](ledgers/MODULE_DATA.csv) and other [EC-04](plan/EC_REGISTER_2.md)
  dependencies are separate from renderer retirement.
