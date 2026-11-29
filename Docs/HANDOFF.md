# Current Handoff

## Current state

Source revision `ff26d68303ce7b4751a11789900ccfab8cd4661e` owns distinct AI geometry inputs for flight obstacles and area turns. [#57](https://github.com/JEschete/VS-NativePort/issues/57) records the milestone's verification.

Frames capture AI model placement and flags separately from named position/tile links, slot models and battle models. Flight obstacles consume captured AI positions and dimensions; area turns consume captured named positions. Independent captures survive source teardown and owner retirement. An owned AI model that differs from its published body retains a deferred error; unrelated named-link queries do not consume it.

Ground collision, pursuit/candidate presence, target-height/distance and decision-player queries read captured AI dimensions, staged positions and distance rows. Command, perception/decision distance and planner-preparation producers refresh only the affected actor through its existing mutation binding. They do not refresh geometry, other frames or query work.

Frames own bounded actor order and command-suspension values. Ground, flight, movement, candidate, decision, scripted-route and framed relationship iteration consume the capture. Installed slot identities remain separate from mutable actor-header IDs. Malformed-list errors remain deferred until a consuming query.

Frames own position, current/previous tile, movement, facing and collision values for all seventeen model slots, distinct from the sixteen AI slots. Collision and frame capture share published body/second-body bindings; missing owned bodies cannot borrow foreign table mirrors.

Room inputs own bounds/flight-ceiling/contact values, decoded area routes, route-step codes, gate ends, eight waypoints, four patrol rows, tile flags, special heights and bounded direction payloads. Platform inputs own poses/bounce offsets and target/dwell results. Capture preserves distinct source capacities and deferred malformed-input errors. Contact and reservation producers refresh only their frame's affected inputs while preserving temporary direction edits and RNG/probe work.

Native AI callers pass operation-local work through path and decision callbacks. The room retains only continuation values; retirement rejects stale work/RNG publication, and captured AI bindings reject same-address component replacement. Cache entry restarts movement RNG while preserving budget/probe continuation; capture alone does not restart it.

The real target query owns models, poses, shapes, grids and ordered occluders, using published expected components and stable identities ([perception](https://github.com/JEschete/VS-NativePort/issues/57#issuecomment-7246109038)). Movement, motion, death settling, shadows, platforms and gimmicks carry operation-local collision inputs/work; old probe/support globals and mappings are retired. Captured geometry survives teardown, while live stores check room/actor generations ([movement](https://github.com/JEschete/VS-NativePort/issues/57#issuecomment-7245621635)).

The [#55 actor ownership handoff](https://github.com/JEschete/VS-NativePort/issues/55#issuecomment-7235106314) and the adopted normal single-hit physical action 1 path in [#56](https://github.com/JEschete/VS-NativePort/issues/56#issuecomment-7239339298) remain complete.

## Work in progress

[#57](https://github.com/JEschete/VS-NativePort/issues/57) remains open. Primary AI model/link readers, battle-model inputs, remaining AI values and room readiness/engagement values still need adoption. Producer-time and mutating roster consumers need checked bindings. Primary post-callback mutation and navigation-override allocation lifetimes also need completion. The planner still publishes temporary buffers globally and modifies live simulated stats.

## Next

Adopt primary geometry through checked source bindings, preserving the distinction between a passed primary state, the frame's cached base AI state and a navigation override. Complete post-callback reload/store and independent override-allocation lifetime checks; do not silently rebind a retired source. Preserve nullable sources and same-frame visibility after actual producers without resetting unrelated inputs or work.

Finish remaining room/actor input adoption and isolate planner simulation and its actual preview/hit-calculation consumers. Verify complete producer-to-cleanup acceptance and exact-revision CI. Do not shallow-copy pointer-bearing AI state or room engaged-list pointers. Publish verified milestones without treating them as completion. The owner-authorized endpoint is #57 closure; do not start the next issue without further authorization.

## Open limits

Complete frame/navigation/planning ownership and final complete-context controller/reset acceptance remain under [#57](https://github.com/JEschete/VS-NativePort/issues/57). Caller-managed AI model sources must name complete actor records; named position/tile sources must remain valid during capture. The current capture does not retire every raw producer or primary reader. Other action families retain their explicit compatibility route. Equipment/asset and effect retirement remain under [#58](https://github.com/JEschete/VS-NativePort/issues/58) and [#61](https://github.com/JEschete/VS-NativePort/issues/61); this is not full combat or M8 completion.

Unchanged image-conversion test tidy findings remain separately tracked in [#531](https://github.com/JEschete/VS-NativePort/issues/531); no quality baseline was refreshed.

The latest [controlled controller comparison](https://github.com/JEschete/VS-NativePort/issues/57#issuecomment-7249512827) verifies the preceding roster milestone, not subsequent scalar/geometry revisions. Fresh controller acceptance remains part of integration. Comparisons use the opt-in stepped AI budget and recorded dialogue edges with physical input disabled. Default wall-clock runs are not asserted deterministic, and accelerated captures do not certify real-time audio quality. The [cross-region script-offset diagnostic](https://github.com/JEschete/VS-NativePort/issues/59#issuecomment-7238503115) remains separate.

Keep `resources\rood-reverse` read-only and disc-derived captures, data, dumps and BIOS files out of commits or issue attachments. Evidence remains on the issues, not in this handoff.
