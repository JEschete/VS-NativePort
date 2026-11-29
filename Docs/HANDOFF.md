# Current Handoff

## Current state

Source revision `c66c932d25888bb57ff9f86826b3454f45a3882b` adopts checked primary AI callback lifetimes. [#57](https://github.com/JEschete/VS-NativePort/issues/57) records verification and remaining acceptance.

Movement, decision, execution, command and perception adapters retain the source supplied at entry, rather than rebinding a later occupant of its slot. Reloads and stores check the captured room and AI component generations. Owner lookup uses native allocations, including pending actors, rather than mutable table mirrors. A handled decision callback also checks its source before returning.

Production navigation overrides have separate allocation generations. Cleanup retires their metadata before freeing storage; session invalidation clears it without reading the former arena. Parent AI replacement, detachment and same-address allocation reuse cannot revive an older query. Caller-managed sources must remain valid until their operation returns.

Frames capture AI model geometry separately from named position/tile links, slot models and battle models. Flight obstacles use captured AI positions and dimensions; area turns use captured named positions. Owned model mismatches retain deferred errors without invalidating unrelated named-link queries.

Frames own bounded actor order and command-suspension values, AI dimensions, staged positions and distance rows. Installed identities remain separate from mutable header IDs. Command, perception/decision distance and planner-preparation producers refresh the affected actor without rebinding its owner, changing other frames or resetting work.

All seventeen model slots have owned position, tile, movement, facing and collision values, distinct from the sixteen AI slots. Collision and frame capture share published body/second-body bindings; missing owned bodies cannot borrow foreign mirrors.

Room inputs own bounds, ceiling/contact values, routes, route steps, gate ends, eight waypoints, four patrol rows, terrain flags/heights and bounded directions. Platform inputs own poses/bounce offsets and target/dwell results, preserving distinct capacities and deferred errors. Contact/reservation producers refresh only affected inputs; temporary directions, RNG and probe work remain independent.

Native AI callers pass operation-local work through path and decision callbacks. The room retains continuation values only. Retirement rejects stale work/RNG publication; cache entry restarts movement RNG while preserving budget/probe continuation.

Target perception owns models, poses, shapes, grids and ordered occluders through expected components and stable identities ([perception](https://github.com/JEschete/VS-NativePort/issues/57#issuecomment-7246109038)). Movement, motion, death settling, shadows, platforms and gimmicks use operation-local collision inputs/work; old probe/support globals and mappings are retired ([movement](https://github.com/JEschete/VS-NativePort/issues/57#issuecomment-7245621635)).

The [#55 actor ownership handoff](https://github.com/JEschete/VS-NativePort/issues/55#issuecomment-7235106314) and the adopted normal single-hit physical action 1 path in [#56](https://github.com/JEschete/VS-NativePort/issues/56#issuecomment-7239339298) remain complete.

## Work in progress

[#57](https://github.com/JEschete/VS-NativePort/issues/57) remains open. Primary model/link readers, distinct battle-model inputs, remaining AI values and room readiness/engagement values need owned input adoption. Remaining producer-time and mutating roster consumers need checked bindings. The planner still publishes temporary buffers globally and modifies live simulated stats.

## Next

Adopt primary geometry using the checked source, not the frame's cached base AI row. Preserve independently allocated overrides and same-frame visibility after actual producers without resetting unrelated inputs or work.

Respect each source's minimum extent: flight/wander flag callers can supply only the twelve-byte model prefix; radial/target orientation needs model-instance fields; perception and boss record fields require a complete actor record. Do not blindly apply the full-record geometry capture to prefix-only inputs.

Finish remaining room/actor input adoption and isolate planner simulation and its actual preview/hit-calculation consumers. Verify complete producer-to-cleanup acceptance and exact-revision CI. Do not shallow-copy pointer-bearing AI state or engaged-list pointers. Publish verified milestones without treating them as completion. The owner-authorized endpoint is #57 closure.

## Open limits

Complete frame/navigation/planning ownership and final complete-context controller/reset acceptance remain under [#57](https://github.com/JEschete/VS-NativePort/issues/57). Current callback guards do not establish that all primary input readers and producers are migrated.

Strict controller trace parity is not established: the known [cross-region script-offset diagnostic](https://github.com/JEschete/VS-NativePort/issues/59#issuecomment-7238503115) recurs in the latest comparison. Retain that field and report its discrepancy separately from the matching gameplay fields and captures; do not weaken the comparison or claim zero differing frames. Controller comparisons use opt-in stepped AI budgets and recorded dialogue edges with physical input disabled. Default wall-clock determinism and accelerated audio fidelity are not certified.

Other action families retain their explicit compatibility route. Equipment/assets and effect retirement remain under [#58](https://github.com/JEschete/VS-NativePort/issues/58) and [#61](https://github.com/JEschete/VS-NativePort/issues/61); this is not full combat or M8 completion. Unchanged image-conversion test tidy findings remain separately tracked in [#531](https://github.com/JEschete/VS-NativePort/issues/531); no quality baseline was refreshed.

Keep `resources\rood-reverse` read-only and disc-derived captures, data, dumps and BIOS files out of commits or issue attachments. Evidence remains on the issues, not in this handoff.
