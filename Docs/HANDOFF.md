# Current Handoff

## Current work

`main` from `196435ba1`: [#648](https://github.com/JEschete/VS-NativePort/issues/648#issuecomment-8098497103)
is in progress. Native chest and enemy loot, stable item sorting and checked stack consumption use item
identities. The current catalog work adds individually authored item help to the shared text owner.

## Next step

Follow the native name and help bindings through loot, inventory and equipment. Use the isolated
first-save chest route on the issue to compare stock and authored controller runs. Keep the regression
baseline intact and use focused Release checks, not a full Debug suite.

## Open limits

- The targeting volume accepts combined weapon extents through 255; larger sums are refused rather than wrapped.
- Loading the authored room is not the same as claiming the chest. Names/help must preserve row ordering
  at the native presentation destination (#636); the topmost compatibility queue cannot do this.
- Workshop, rename, loot prompts, typed equipment appearance and its three narrow model fields are still
  open. Authored use, equipment combat, save/reload and card refusal still require integrated verification.
- The legacy card writer has no live caller. Native saves are the in-game path; the external combat player
  does not establish learning, save or card acceptance.