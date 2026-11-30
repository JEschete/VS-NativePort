# Current Handoff

## Current state

Source revision: `306fbaf60dccb9691903fa39884b9c5d7c701b7a`.

[#57](https://github.com/JEschete/VS-NativePort/issues/57) remains open. The planner's explicit-workspace path and captured-frame candidate scoring/readiness have advanced: candidate scores consume captured conditions and classifications; readiness consumes captured action-usability inputs and validates room generation and roster actor identity before using captured hostile state. Frame-driven candidate simulation now passes its captured frame into action preview; actor, weapon-drawn and spawn queries resolve through captured planning bindings and refuse retired or mismatched actors. Independent target-position snapshots across two interleaved frames are now covered. Current-revision Debug controller evidence for runtime revision `14ba3d6145c73293c62620ef406681a06b8d78f1` is posted on [#57](https://github.com/JEschete/VS-NativePort/issues/57#issuecomment-7264506168).

Frame-driven candidate simulation and action preview now share one checked resolver for captured planning-actor bindings. It rejects stale room-bound contexts, invalid or duplicate actor IDs, retired bindings and actor-table replacements rather than selecting another actor.

## Work in progress

- `ActionPreviewLive::LiveWorld` uses captured actor bindings for frame-driven preview, but still requires the live actor table to match and uses live pose/limb geometry and action callbacks. Its framed collision path lazily captures and reuses one owned collision context throughout a preview query; that context is not yet part of the AI frame.
- Combat action trajectories now also retain one lazily captured owned collision context per query; preview and execution share the owned trace and hit-conversion helpers. This does not yet move collision inputs into the AI frame.
- Other planner and AI consumers still need typed inputs and checked bindings; do not extend global compatibility bridges as the destination.
- Complete producer-to-consumer-to-reset/cleanup verification, independent/interleaved queries, failure and repeated-entry coverage remain outstanding.
- The controller replay establishes movement, target, damage, and a reset/re-entry in Debug, but is accelerated and does not establish audio quality or full issue acceptance.
- Interleaved candidate target-position snapshots pass in Debug and Release; this does not establish the full producer/consumer lifecycle across independently interleaved AI queries.
- Debug and Release collision-context/action-preview selections pass, including lazy per-query collision-context capture/reuse; gameplay and full context-lifecycle gates remain open.

## Next

1. Continue #57 only. Migrate pose/limb geometry and action-state inputs through the framed preview path without falling back to global state.
2. Verify the selected slice's Debug/Release behavior, stale-binding failures, interleaving and reset/repeated-entry paths; retire the compatibility bridge only when its consumers are gone.
3. Keep #57 open until every acceptance criterion passes; do not proceed to #58 first.

## Open limits

Frame capture is not yet end-to-end query ownership. The legacy unframed `LiveCandidateSimulation` path still reads actor records globally; frame-driven candidate positions use captured model inputs but still validate against the live actor table. Frame-aware preview and combat action trajectories retain their own collision context per query, independently of the AI frame, and still use global model/pose and action callbacks. The original module entrypoints remain on the compatibility overloads. The Debug controller replay on runtime revision `14ba3d6145c73293c62620ef406681a06b8d78f1` is posted on #57. The interleaving test covers captured target positions and the collision test covers lazy context reuse; neither establishes complete context ownership/lifecycle, Release gameplay, or issue completion.

Keep disc-derived captures, data, dumps and BIOS files out of commits or issue attachments. The decomp submodule was removed (plan D2); native code and its Git history are the behavior reference. Evidence belongs on the issue, not in this handoff.
