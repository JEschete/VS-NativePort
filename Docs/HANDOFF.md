# Current Handoff

## Current state

Code revision: `fa8eee56d50d35040e6b707de249003861d8d1fd`.

[#57](https://github.com/JEschete/VS-NativePort/issues/57) is complete. AI navigation, perception and collision queries
run on owned frame contexts: room, route, terrain, platform, roster and actor inputs are captured per frame; the planner
workspace owns its passes, caches, projected stats and stats capture; framed action previews read captured actor
bindings, skeleton poses and action-queue inputs, and trace through an owned collision context. The planner's global
bridges are retired. Evidence (tests, parity sweep, Debug and Release controller replays, CI) is on the issue.

Frame traces record each event thread's script cursor as `{region, offset, generation, mounted}` instead of a process
address, so two runs of the same input produce identical traces ([#59](https://github.com/JEschete/VS-NativePort/issues/59)).
`regression.py` maps those cursors to the existing fingerprint schema, so replay baselines are unchanged.

## Work in progress

[#58](https://github.com/JEschete/VS-NativePort/issues/58) is blocked at the runtime-adoption boundary: the
current content store exposes materials but no semantic item-definition catalog, and the extracted item catalog
contains only materials. The live inventory and save snapshot still use fixed category records. Do not invent stable
IDs from legacy slots or add an unused registry. Investigation evidence and the next observation are on
[#58](https://github.com/JEschete/VS-NativePort/issues/58#issuecomment-7283005062); the missing content tables and
consumer adoption remain tracked in [#499](https://github.com/JEschete/VS-NativePort/issues/499).

## Next

Resume #58 when #499 provides a semantic item/equipment definition table and native loader. Adopt one real
equip/update-to-versioned-save/restore operation with validated stable definition references, preserving current
capacity and gameplay policy. #45 and #47 handoffs are closed.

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