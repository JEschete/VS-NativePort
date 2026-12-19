# Current Handoff

## Code checkpoint

`9bb7b0bdedd963b7e949c8bebb57cf46eef16878` repairs reproduced native text-fixture
over-reads and adds sanitizer-only Windows fiber stack tracking under
[#644](https://github.com/JEschete/VS-NativePort/issues/644).
The diagnostic-retention checkpoint is also published and green.
Confirm the new checkpoint's exact-revision CI.

Inventory/material/recipe milestones remain published under
[#542](https://github.com/JEschete/VS-NativePort/issues/542#issuecomment-7864195061).
Storage [#642](https://github.com/JEschete/VS-NativePort/issues/642#issuecomment-7863814909)
and native-stat display
[#643](https://github.com/JEschete/VS-NativePort/issues/643#issuecomment-7864865659)
are closed, as are #640/#641.

## Work in progress

The original issue-wide Release run reported Windows heap corruption without a
retained seed/test. The repaired runner now preserves failed process diagnostics.
Separate normal partitions and a seeded debugger control passed, but those
alone did not establish a repair.

Sanitizer isolation reproduced undersized MENU12 fixture buffers and an
uninitialized MENUD fixture text table; both are repaired without changing
production text behavior. Instrumented fibers now report their real stacks,
without running game entry during setup. Ordinary lifecycle controls pass.

The full sanitizer non-extraction run completed without a bounds/lifetime
report. Its path-dependent audio failures were resolved by staging the
diagnostic executable at the conventional build-directory depth and rerunning
those controls, not by changing tests. Uninstrumented-library/STL annotation
and Windows allocation-classification limits remain explicit on #644.
The original unrecorded heap event is not assigned an invented cause.

## Next step

Run the retained, current-source normal regression/replays and Debug integration
gates after these repairs. Any recurrence must now retain its seed, test and
native exit status. Keep the assertion floor and replay fingerprints unchanged.
Do not close #644 merely because a subset passes.

Finish #542's original loot/controller gate as well. The original first-save
room has an unopened, unlocked loot chest; no HP, inventory or event editing is
needed. Workshop, equipment, storage, save and reload controller routes are
already verified.

Close #542 only after every acceptance criterion passes; continue with #499
afterward and apply #520's authoring rules throughout.

## Open limits

#644 and the final #542 integration/loot gates remain open. The current native
code has no successful complete regression claim. Shared item-definition
authoring and remaining action catalogs belong to #499.

Renderer retirement remains #635/#638/#636/#556/#639/#637 after the closed #604
foundation. Physical input is unchanged; the camera uses the physical left stick.
Phase 2 follows base-game gates and live toggles; widescreen #90/#92 remains
hidden preparation pending a separate exposure decision.
