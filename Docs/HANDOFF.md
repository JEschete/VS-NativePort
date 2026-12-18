# Current Handoff

## Code checkpoint

`83b0e9d33` retires the legacy live controller storage for
[#489](https://github.com/JEschete/VS-NativePort/issues/489), following the
native-settings codec and typed-reader checkpoints. Commands, results,
exact CI revisions and closure evidence belong on that issue.

## Work in progress

The owner authorizes the agreed completion queue. EC-07's legacy input view
is deleted: readers and poll/reset writers share native controller state,
and player settings have explicit save-layout codecs. Input behavior and
controller replays are verified; #489 owns its publication and closure gate.
The next inventory migration has been scoped but no live inventory consumer
is migrated by this checkpoint.

## Next step

After #489's final checkpoint is green and the issue is closed, continue
with #542: handle-based live inventory operations, equipment/menu/loot and
workshop consumers, native save capture/restore, and retirement of the live
record adapter. Preserve capacity policies and supported old saves. Then
complete #499's remaining catalog/runtime/authoring gates. Apply #520's
authoring rules throughout; its aggregate acceptance comes later.

## Open limits

Inventory remains PS1-shaped in live memory; #542 must not be closed for
the existing persistence-only `InventoryModel` slice. Physical input
behavior is unchanged; the camera still consumes the physical left stick.
The native renderer foundation is closed under #604, but EC-01's remaining
families stay with #635/#638/#636/#556/#639 and final retirement #637.
Phase 2 follows the base-game gates and live-toggle contract. Widescreen
#90/#92 remains hidden preparation until a separate exposure decision.
