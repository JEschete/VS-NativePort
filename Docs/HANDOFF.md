# Current Handoff

## Current state

Source revision: `679df7b0703c864d5ae0970ae9be908957a95348`.

[#57](https://github.com/JEschete/VS-NativePort/issues/57) remains open. The planner's explicit-workspace path and captured-frame candidate scoring/readiness have advanced: candidate scores consume captured conditions and classifications; readiness consumes captured action-usability inputs and validates room generation and roster actor identity before using captured hostile state. Frame-driven candidate simulation now passes its captured frame into action preview; actor, weapon-drawn and spawn queries resolve through captured planning bindings and refuse retired or mismatched actors.

Frame-driven candidate simulation and action preview now share one checked resolver for captured planning-actor bindings. It rejects stale room-bound contexts, invalid or duplicate actor IDs, retired bindings and actor-table replacements rather than selecting another actor.

## Work in progress

- `ActionPreviewLive::LiveWorld` uses captured actor bindings for frame-driven preview, but still requires the live actor table to match and uses live pose/limb geometry and action callbacks. Its frame-driven collision trace now uses an owned per-query collision context.
- Other planner and AI consumers still need typed inputs and checked bindings; do not extend global compatibility bridges as the destination.
- Complete producer-to-consumer-to-reset/cleanup verification, independent/interleaved queries, failure and repeated-entry coverage remain outstanding.
- Genuine controller-driven movement, target and damage evidence is still required.

## Next

1. Continue #57 only. Trace the candidate simulation and action-preview path from its frame-aware producer through `LiveWorld`, collision callbacks and result publication; migrate a complete bounded slice without silently falling back to global inputs.
2. Verify the selected slice's Debug/Release behavior, stale-binding failures, interleaving and reset/repeated-entry paths.
3. Use a genuine controller sequence in the full prologue/combat flow to establish movement, target and damage behavior. Post concrete evidence on #57 and close only after every acceptance criterion passes; do not proceed to #58 first.

## Open limits

Frame capture is not yet end-to-end query ownership. The legacy unframed `LiveCandidateSimulation` path still reads actor records globally; frame-driven candidate positions use captured model inputs but still validate against the live actor table. Frame-aware `LiveWorld` captures collision inputs into an owned context per trace, independently of the AI frame, and still uses global model/pose and action callbacks. The original module entrypoints remain on the compatibility overloads. This slice does not establish full preview/hit parity, interleaved context ownership, full combat behavior, or issue completion.

Keep `resources\rood-reverse` read-only and disc-derived captures, data, dumps and BIOS files out of commits or issue attachments. Evidence belongs on the issue, not in this handoff.
