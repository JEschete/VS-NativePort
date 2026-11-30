# Current Handoff

## Current state

Code revision: `7ae19b3c08c85c41238c332c3adbd7abe49595c9`.

[#57](https://github.com/JEschete/VS-NativePort/issues/57) is complete. AI navigation, perception and collision queries
run on owned frame contexts: room, route, terrain, platform, roster and actor inputs are captured per frame; the planner
workspace owns its passes, caches, projected stats and stats capture; framed action previews read captured actor
bindings, skeleton poses and action-queue inputs, and trace through an owned collision context. The planner's global
bridges are retired. Evidence (tests, parity sweep, Debug and Release controller replays, CI) is on the issue.

Frame traces record each event thread's script cursor as `{region, offset, generation, mounted}` instead of a process
address, so two runs of the same input produce identical traces ([#59](https://github.com/JEschete/VS-NativePort/issues/59)).
`regression.py` maps those cursors to the existing fingerprint schema, so replay baselines are unchanged.

## Work in progress

None.

## Next

Await the owner's choice of the next ordered issue (#4, #217). The lowest open ordered issue is #58.

## Open limits

- [#540](https://github.com/JEschete/VS-NativePort/issues/540): AI states, room AI storage and the arena orbit still live
  in the game heap behind slot-indexed globals.
- [#541](https://github.com/JEschete/VS-NativePort/issues/541): hit-resolution scratch and the damage calculators' live
  action-state and stat bindings.
- [#488](https://github.com/JEschete/VS-NativePort/issues/488): the overlay arena keeps the original's overlapping slot
  offsets (EC-05).
- [#59](https://github.com/JEschete/VS-NativePort/issues/59): only the trace observation is fixed; typed VM step results,
  bounded script views and owned cancellable execution remain.
- The prologue's enemies spawn in special mode and never run a framed preview; the parity sweep on #57 is the
  framed-preview evidence. The accelerated controller replay does not certify audio. Release Desktop builds write no
  frame trace by design (`kEnableDetailedGameLogging`), so Release controller evidence is captures matched to Debug.

Keep disc-derived captures, data, dumps and BIOS files out of commits or issue attachments. The decomp submodule was
removed (plan D2); native code and its Git history are the behavior reference. Evidence belongs on the issue, not in
this handoff.