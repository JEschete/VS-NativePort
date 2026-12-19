# Current Handoff

## Code checkpoint

`39545b4dccd930a4f682864fdda4e843fc2f9705` publishes inventory acceptance
boundaries and the remaining hazard triage; its exact-revision CI passed.
[Checkpoint and dispositions](https://github.com/JEschete/VS-NativePort/issues/542#issuecomment-7868668459).
Native code is unchanged since `e5b89e945bb8f72fe65e9e75b46d190af0afbc17`,
which includes the fixture-bounds and sanitizer fiber repairs in `9bb7b0bde`.

## Current state

[#542](https://github.com/JEschete/VS-NativePort/issues/542) has verified native
inventory ownership, unchanged policy defaults, direct native save state and
explicit hazard dispositions. The first four acceptance criteria are checked.
Original loot claim, normal save and fresh-process reload are now verified,
alongside the earlier storage, original/authored workshop and equipment routes.
[Controller evidence](https://github.com/JEschete/VS-NativePort/issues/542#issuecomment-7868163519).
Storage #642 and native-stat display #643 are closed, as are #640/#641.

The complete current-source Release regression, Debug non-extraction selection,
both canonical replay sets and full sanitizer non-extraction selection pass.
[Verification and remaining limit](https://github.com/JEschete/VS-NativePort/issues/644#issuecomment-7869199272).
Neither the assertion floor nor the replay fingerprints changed.

[#644](https://github.com/JEschete/VS-NativePort/issues/644) is still blocked:
the original `0xc0000374` event has not reproduced, and its randomized seed,
test and stack were lost by the old runner. The Windows archive has no dump.
Diagnostic retention and the two reproduced text-fixture over-reads are repaired,
but they are not claimed to identify that original heap writer.

## Next useful observation

A recurrence must supply the retained partition/seed/test plus a heap-failure
stack or sanitizer producer report. A runnable instrumented image and its symbols
remain available as documented on #644; disposable duplicate build outputs were
removed. The sanitizer's uninstrumented-dependency limits remain explicit there.

Do not repeat the same passing matrix without a new observation or native change,
invent a causal fix, or weaken the acceptance criteria. Keep #644 and #542 open
until the original fault's gate is resolved. #499 has not been started; resume the
approved order there only after #542, applying #520's authoring rules throughout.

## Open limits

The remaining blocker is #644's unisolated original heap event, not a failing
current regression or an unverified loot route. Shared item-definition
authoring and remaining action catalogs remain #499; presentation aliases and
other retained limits are not hidden by the inventory-handle migration.

Renderer retirement remains #635/#638/#636/#556/#639/#637 after the closed #604
foundation. Physical input is unchanged; the camera uses the physical left stick.
Phase 2 follows base-game gates and live toggles; widescreen #90/#92 remains
hidden preparation pending a separate exposure decision.
