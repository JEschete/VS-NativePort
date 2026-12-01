# Current Handoff

## Current state

Code revision: `46ce8ce0ea57b978277ebcd245e2e012297c9c7e` ([CI](https://github.com/JEschete/VS-NativePort/actions/runs/46597975740) green).

[#60](https://github.com/JEschete/VS-NativePort/issues/60) remains open. Following the owner's direction, migrate the 17 menu screens beyond Break Arts; Options and Rename now use framework-owned screen instances. Their model/navigation state is instance-owned, but shared framework presentation state and some live compatibility bindings remain. See the [Options checkpoint](https://github.com/JEschete/VS-NativePort/issues/60#issuecomment-7303808131) and [Rename checkpoint](https://github.com/JEschete/VS-NativePort/issues/60#issuecomment-7304033745).

## Next

Migrate the Manual screen onto an owned instance, tracing its nested help-page state, loaded buffers, back/exit paths and reset cleanup. Preserve the existing controller and visual behavior; do not mark #60 complete from typed wrappers or unit tests alone. Fifteen of the 17 requested screens and controller parity remain.

## Open limits

- The framework still shares menu rows, cursors, text-box ordering and background storage, and its overlay reset has a central fan-out.
- [#542](https://github.com/JEschete/VS-NativePort/issues/542): the live inventory remains PS1-shaped `InventoryContents`; related capacity/narrow-ID hazards and material/workshop limits remain open.
- [#540](https://github.com/JEschete/VS-NativePort/issues/540): AI state, room AI storage and arena orbit remain in the game heap behind slot-indexed globals.
- [#541](https://github.com/JEschete/VS-NativePort/issues/541): hit-resolution scratch and damage calculators still bind live action state and stats.
- [#488](https://github.com/JEschete/VS-NativePort/issues/488): the overlay arena retains overlapping slot offsets (EC-05).
- Re-entered prologue captures after soft reset differ in animated sprite/background-effect pixels while the event VM timeline matches; presentation timing is outside the VM.
- Release Desktop builds intentionally omit frame traces and detailed logs.

Keep disc-derived captures, saves, data, dumps and BIOS files out of commits and issue attachments. The decomp submodule was removed; native code and its Git history are the behavior reference. Post evidence once, on the relevant issue.
