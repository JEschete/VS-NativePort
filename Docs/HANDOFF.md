# Current Handoff

## Current state

Source revision: `c72549f87e81feccba3b536f85ff5077d7c8bd25`.

[#57](https://github.com/JEschete/VS-NativePort/issues/57) remains open. The planner's explicit-workspace path and captured-frame candidate scoring/readiness have advanced: candidate scores consume captured conditions and classifications; readiness consumes captured action-usability inputs and validates room generation and roster actor identity before using captured hostile state. Frame-driven aimed simulation now reads the target model position from its captured frame, and the frame parameter is read-only. The latest evidence is on [#57](https://github.com/JEschete/VS-NativePort/issues/57#issuecomment-7263436229).

## Work in progress

- Candidate preview/hit paths still resolve actors and collision through live tables and `LiveWorld`; limb-level geometry still uses live model state.
- Other planner and AI consumers still need typed inputs and checked bindings; do not extend global compatibility bridges as the destination.
- Complete producer-to-consumer-to-reset/cleanup verification, independent/interleaved queries, failure and repeated-entry coverage remain outstanding.
- Genuine controller-driven movement, target and damage evidence is still required.

## Next

1. Continue #57 only. Trace the candidate simulation and action-preview path from its frame-aware producer through `LiveWorld`, collision callbacks and result publication; migrate a complete bounded slice without silently falling back to global inputs.
2. Verify the selected slice's Debug/Release behavior, stale-binding failures, interleaving and reset/repeated-entry paths.
3. Use a genuine controller sequence in the full prologue/combat flow to establish movement, target and damage behavior. Post concrete evidence on #57 and close only after every acceptance criterion passes; do not proceed to #58 first.

## Open limits

Frame capture is not yet end-to-end query ownership. `LiveCandidateSimulation` still reads actor records and battle actors globally, and `ActionPreviewLive::LiveWorld` still uses global actor, model and collision callbacks for preview/hit resolution. Capturing the aimed target's model position does not establish preview/hit parity, full combat behavior, or issue completion.

Keep `resources\rood-reverse` read-only and disc-derived captures, data, dumps and BIOS files out of commits or issue attachments. Evidence belongs on the issue, not in this handoff.
