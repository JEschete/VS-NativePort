# Current Handoff

## Current state

Code revision: `dce2005fe82370bf56e6554b26eab00b8312eb9f` ([Source Quality CI](https://github.com/JEschete/VS-NativePort/actions/runs/46603172580) green).

[#60](https://github.com/JEschete/VS-NativePort/issues/60) is open. The owner-directed scope is to migrate the 17 menu screens beyond Break Arts. Options, Rename, Unlock Notifications and a Manual slice now use framework-owned instances. Manual owns its lifecycle/topic state and help resources, but shared presentation/cursor compatibility state remains. Thirteen screens remain; controller parity is not demonstrated. The latest evidence is [the Unlock and Manual checkpoint](https://github.com/JEschete/VS-NativePort/issues/60#issuecomment-7304832690).

The exact-head CI for the Manual resource commit first found a stale source assertion and then a guard scanner that included test fixtures. Both were fixed in `dce2005fe`; the full encounter adaptation suite and the exact-revision CI now pass.

## Next

Migrate Game Over as the next remaining screen. Trace its MENU7 state, GAMEOVER.BIN request/buffer, reset, exit and re-entry paths; move state and resources into a framework-owned instance while preserving the Data and Container Save callers. Verify focused Debug and Release tests and the applicable controller route before claiming adoption.

## Open limits

- The framework still shares menu rows, cursors, text-box ordering and background storage, and its overlay reset has a central fan-out.
- [#542](https://github.com/JEschete/VS-NativePort/issues/542): the live inventory remains PS1-shaped `InventoryContents`; related capacity/narrow-ID hazards and material/workshop limits remain open.
- [#540](https://github.com/JEschete/VS-NativePort/issues/540): AI state, room AI storage and arena orbit remain in the game heap behind slot-indexed globals.
- [#541](https://github.com/JEschete/VS-NativePort/issues/541): hit-resolution scratch and damage calculators still bind live action state and stats.
- [#488](https://github.com/JEschete/VS-NativePort/issues/488): the overlay arena retains overlapping slot offsets (EC-05).
- Re-entered prologue captures after soft reset differ in animated sprite/background-effect pixels while the event VM timeline matches; presentation timing is outside the VM.
- Release Desktop builds intentionally omit frame traces and detailed logs.

Keep disc-derived captures, saves, data, dumps and BIOS files out of commits and issue attachments. The decomp submodule was removed; native code and its Git history are the behavior reference. Post evidence once, on the relevant issue.
