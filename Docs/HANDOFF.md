# Current Handoff

## Code checkpoint

`bd838a7d90e83e687d29b9126f593ae256fb4cee` preserves failed native-test
diagnostics under [#644](https://github.com/JEschete/VS-NativePort/issues/644).
It fixes the runner's lost diagnostics, not the native heap-corruption event.
Confirm this checkpoint's exact-revision CI.

The native inventory/material/recipe milestones remain published under
[#542](https://github.com/JEschete/VS-NativePort/issues/542#issuecomment-7864195061).
Storage blocker [#642](https://github.com/JEschete/VS-NativePort/issues/642#issuecomment-7863814909)
and full-width stat presentation
[#643](https://github.com/JEschete/VS-NativePort/issues/643#issuecomment-7864865659)
are closed, as are #640/#641.

## Work in progress

The first issue-wide Release regression attempt on the current native code
terminated with Windows heap corruption. The runner discarded the partial XML,
so its original failing test and random seed were lost. All three retained
partition reruns passed independently, but that does not establish a repair.
Catch2 defaults to randomized order.

A fixed-seed non-extraction run is being observed under the native debugger.
The SDK debugger's mixed DLLs could not initialize; a session-local copy uses
the system engine without changing the shared installation or verifier settings.
Current observations and next evidence are on
[#644](https://github.com/JEschete/VS-NativePort/issues/644#issuecomment-7865308573).

## Next step

Isolate and repair #644's native producer/lifetime fault using retained test
identity, seed and stack evidence; do not infer a cause from passing subsets.
Keep the assertion floor and replay fingerprints unchanged.

Then complete #542's original loot/controller gate and final current-source
Debug/Release regression/replays. All affected hosts, including Combat Lab,
Extract and the launcher, have been built in both configurations.
The original and authored workshop, equipment, storage, save and reload routes
are verified; they are not substitutes for the remaining gates.

Close #542 only after every acceptance criterion passes; continue with #499
afterward and apply #520's authoring rules throughout.

## Open limits

#644 remains open. The current native code has no successful complete regression
claim; independently passing partitions and historical replays are not that
claim. Original loot/controller acceptance is also unfinished. Shared
item-definition authoring and remaining action catalogs belong to #499.

The renderer foundation is closed under #604; remaining EC-01 families are
#635/#638/#636/#556/#639 and final retirement #637. Physical input is unchanged;
the camera uses the physical left stick. Phase 2 follows base-game gates and
live toggles. Widescreen #90/#92 remains hidden preparation pending a separate
exposure decision.
