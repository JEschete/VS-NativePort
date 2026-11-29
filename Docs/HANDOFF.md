# Current Handoff

## Current state

Source revision: `14ba3d6145c73293c62620ef406681a06b8d78f1`.

[#57](https://github.com/JEschete/VS-NativePort/issues/57) remains open. The planner's explicit-workspace path and captured-frame candidate scoring/readiness have advanced: candidate scores consume captured conditions and classifications; readiness consumes captured action-usability inputs and validates room generation and roster actor identity before using captured hostile state. Frame-driven candidate simulation now passes its captured frame into action preview; actor, weapon-drawn and spawn queries resolve through captured planning bindings and refuse retired or mismatched actors. Current-revision Debug controller evidence for movement, targeting, damage and reset/re-entry is posted on [#57](https://github.com/JEschete/VS-NativePort/issues/57#issuecomment-7264506168).

Frame-driven candidate simulation and action preview now share one checked resolver for captured planning-actor bindings. It rejects stale room-bound contexts, invalid or duplicate actor IDs, retired bindings and actor-table replacements rather than selecting another actor.

## Work in progress

- `ActionPreviewLive::LiveWorld` uses captured actor bindings for frame-driven preview, but still requires the live actor table to match and uses live pose/limb geometry and action callbacks. Its framed collision path lazily captures and reuses one owned collision context throughout a preview query; that context is not yet part of the AI frame.
- Other planner and AI consumers still need typed inputs and checked bindings; do not extend global compatibility bridges as the destination.
- Complete producer-to-consumer-to-reset/cleanup verification, independent/interleaved queries, failure and repeated-entry coverage remain outstanding.
- The controller replay establishes movement, target, damage, and a reset/re-entry in Debug, but is accelerated and does not establish audio quality or full issue acceptance.

## Next

1. Continue #57 only. Migrate pose/limb geometry and action-state inputs through the framed preview path without falling back to global state.
2. Verify the selected slice's Debug/Release behavior, stale-binding failures, interleaving and reset/repeated-entry paths; retire the compatibility bridge only when its consumers are gone.
3. Keep #57 open until every acceptance criterion passes; do not proceed to #58 first.

## Open limits

Frame capture is not yet end-to-end query ownership. The legacy unframed `LiveCandidateSimulation` path still reads actor records globally; frame-driven candidate positions use captured model inputs but still validate against the live actor table. Frame-aware `LiveWorld` owns collision inputs for one preview query, independently of the AI frame, and still uses global model/pose and action callbacks. The original module entrypoints remain on the compatibility overloads. The Debug controller replay on revision `14ba3d6145c73293c62620ef406681a06b8d78f1` is posted on #57; it does not establish the remaining frame ownership, complete interleaving, Release gameplay, or issue-completion gates.

Keep `resources\rood-reverse` read-only and disc-derived captures, data, dumps and BIOS files out of commits or issue attachments. Evidence belongs on the issue, not in this handoff.
