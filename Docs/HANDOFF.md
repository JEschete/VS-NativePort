# Current Handoff

## Code checkpoint

`ca806af3a` implements owned native player settings and explicit saved-layout
codecs for [#489](https://github.com/JEschete/VS-NativePort/issues/489).
The preceding reader checkpoint is `a57ea4554`. Commands, results, exact CI
revisions and remaining limits belong on that issue.

## Work in progress

The owner authorizes the agreed completion queue, starting with #489.
Gameplay, camera, battle, menu, event and movie readers use typed input
snapshots. `LiveSettings` owns native player settings; menu backups no longer
copy its memory representation. Memory-card codecs preserve the original
32-byte layout, and native JSON keeps its existing field/schema contract.
The legacy button/stick/port storage and remaining writers still need
retirement; #489 is not closed.

## Next step

Move the remaining input writers and fixture snapshots onto the owned
`ControllerState`, remove the legacy globals/header/layout records, and add
the EC-07 retirement guard. Verify input timing/reset/device behavior,
settings and save compatibility in Debug/Release and controller replays.
Confirm exact-revision CI before closing #489, then continue with #542/#499.
Apply #520's authoring rules throughout; its aggregate acceptance comes later.

## Open limits

EC-07 retirement is incomplete until the legacy view is deleted and all
behavior gates pass. Physical stick behavior must stay unchanged; the
existing camera route still consumes the physical left stick.
The native renderer foundation is closed under #604, but EC-01's remaining
families stay with #635/#638/#636/#556/#639 and final retirement #637.
Phase 2 follows the base-game gates and live-toggle contract. Widescreen
#90/#92 remains hidden preparation until a separate exposure decision.
