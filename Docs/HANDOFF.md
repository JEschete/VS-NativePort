# Current Handoff

## Current state

Source revision `12b620fd6ca6404c137c99e4cccff3fd9ca06176` adds owned frame terrain inputs to the explicit work and callback lifecycle. [#57](https://github.com/JEschete/VS-NativePort/issues/57) records the terrain verification and controlled controller comparison; the preceding [frame milestone](https://github.com/JEschete/VS-NativePort/issues/57#issuecomment-7247510434) and [source/evidence-reference repair](https://github.com/JEschete/VS-NativePort/issues/535#issuecomment-7247499997) remain separate evidence.

Native AI callers pass operation-local frame work through their path and decision callbacks. The room retains only continuation values; room retirement rejects stale work/RNG publication, and captured AI bindings reject same-address component replacement. Cache entry restarts movement RNG while preserving budget/probe continuation. Capture alone does not restart it.

Frames own tile flags, special terrain heights and bounded direction payloads. Temporary height-filtered direction edits remain local to the query. Reservation producers refresh only their frame's flags; derived room construction refreshes captured inputs after rebuilding the maps, without restarting RNG.

The real target query owns copied models, poses, shapes, grids and ordered occluders; published actors use retained components and stable identities rather than foreign mirrors. [Perception ownership](https://github.com/JEschete/VS-NativePort/issues/57#issuecomment-7246109038) remains adopted.

Movement, motion, death settling, shadows, platforms and gimmicks carry operation-local collision inputs/work; the old probe/support globals and module mappings are retired. Segment inputs remain owned. Captured read-only geometry survives source changes and teardown, while live stores check room/actor generations. [Movement checkpoint](https://github.com/JEschete/VS-NativePort/issues/57#issuecomment-7245621635) records its adopted scope.

The adopted normal single-hit physical action 1 path in [#56](https://github.com/JEschete/VS-NativePort/issues/56) is complete. Controller and AI producers use owned combat inputs/results, generation-qualified delayed impacts and separate presentation consumers. [Acceptance evidence](https://github.com/JEschete/VS-NativePort/issues/56#issuecomment-7239339298) records that closure.

The [#55 actor ownership handoff](https://github.com/JEschete/VS-NativePort/issues/55#issuecomment-7235106314) remains complete. Combat reads and commits expected actor components rather than adopting replaceable borrowed bindings.

## Work in progress

[#57](https://github.com/JEschete/VS-NativePort/issues/57) remains open. Frame work and terrain inputs are explicit and owned, but navigation room scalars/models/AI/roster/platform/route/waypoint inputs remain partly borrowed or global. Primary post-callback mutation and navigation-override allocation lifetimes also remain unfinished. The planner still publishes temporary buffers globally and modifies live simulated stats.

## Next

Own the remaining pointer-free frame/navigation inputs and keep checked mutation bindings separate. Preserve source ordering, bounded refusal and store/callback/reload synchronization. Refresh only inputs changed by immediate producers, without erasing query-local direction work or restarting movement RNG. Do not copy the room's engaged-list pointers or shallow-copy pointer-bearing AI state as a snapshot.

Then isolate planner simulation and its actual preview/hit-calculation consumers. Publish verified milestones and continue through #57's complete producer-to-cleanup acceptance and exact-revision CI. The owner-authorized endpoint is #57 closure; do not start the next issue without further authorization.

## Open limits

Other action families retain their explicit compatibility route. Complete frame/navigation/planning ownership and final complete-context controller/reset acceptance remain open under [#57](https://github.com/JEschete/VS-NativePort/issues/57). Caller-named or unowned inputs require their caller's lifetime during capture; these milestones do not retire every raw actor producer. Equipment/asset and effect ownership retirement remains under [#58](https://github.com/JEschete/VS-NativePort/issues/58) and [#61](https://github.com/JEschete/VS-NativePort/issues/61); this is not full combat or M8 completion.

Unchanged image-conversion test tidy findings discovered by the expanded header scan are tracked separately in [#531](https://github.com/JEschete/VS-NativePort/issues/531); no quality baseline was refreshed.

Controlled comparisons use the opt-in stepped AI budget and recorded dialogue edges with physical input disabled. Live-dialogue runs have demonstrated input-timing variability; default wall-clock runs are not asserted deterministic, and accelerated captures do not certify real-time audio quality. The [cross-region script-offset diagnostic](https://github.com/JEschete/VS-NativePort/issues/59#issuecomment-7238503115) remains separate from combat behavior.

Keep `resources\rood-reverse` read-only and disc-derived captures, data, dumps and BIOS files out of commits or issue attachments. Evidence remains on the issues, not in this handoff.
