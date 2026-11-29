# Current Handoff

## Current state

Source revision `9e9b0577342b3d3ca00b24db28cd171e4c5e1e91` owns actor collision and targeting inputs. [#57](https://github.com/JEschete/VS-NativePort/issues/57) records this milestone's verification.

Ground collision, pursuit/candidate presence, target-height/distance and decision-player queries read captured AI dimensions, staged positions and distance rows. Command, perception/decision distance and planner-preparation producers refresh only the affected actor through its existing mutation binding. Other frames and query work remain unchanged. Read-only inputs survive source teardown and owner retirement.

Frames own bounded actor order and command-suspension values. Ground, flight, movement, candidate, decision, scripted-route and framed relationship iteration consume the capture. Installed slot identities remain separate from mutable actor-header IDs. Captures retain source order after teardown, and malformed-list errors remain deferred until a consuming query.

Frames also own position, current/previous tile, movement, facing and collision values for all seventeen model slots. Collision and frame capture share published body/second-body bindings; missing owned bodies cannot borrow foreign table mirrors. The seventeen model slots remain distinct from the sixteen AI slots, and slot models remain distinct from AI model links and battle models.

Room inputs own bounds/flight-ceiling/contact values, decoded area routes, route-step codes, gate ends, eight waypoints, four patrol rows, tile flags, special heights and bounded direction payloads. Platform inputs own poses/bounce offsets and target/dwell results. Checked mutation bindings remain separate. Platform capture preserves its distinct capacity rules and deferred malformed-input errors.

Contact producers merge with current room writes, then refresh only their own room projection. Reservation release also refreshes that frame's flags. Other frames retain their inputs. These refreshes preserve temporary direction edits and RNG/probe work.

Native AI callers pass operation-local work through path and decision callbacks. The room retains only continuation values; retirement rejects stale work/RNG publication, and captured AI bindings reject same-address component replacement. Cache entry restarts movement RNG while preserving budget/probe continuation; capture alone does not restart it.

The real target query owns models, poses, shapes, grids and ordered occluders, using published expected components and stable identities ([perception](https://github.com/JEschete/VS-NativePort/issues/57#issuecomment-7246109038)). Movement, motion, death settling, shadows, platforms and gimmicks carry operation-local collision inputs/work; old probe/support globals and mappings are retired. Captured geometry survives teardown, while live stores check room/actor generations ([movement](https://github.com/JEschete/VS-NativePort/issues/57#issuecomment-7245621635)).

The [#55 actor ownership handoff](https://github.com/JEschete/VS-NativePort/issues/55#issuecomment-7235106314) and the adopted normal single-hit physical action 1 path in [#56](https://github.com/JEschete/VS-NativePort/issues/56#issuecomment-7239339298) remain complete.

## Work in progress

[#57](https://github.com/JEschete/VS-NativePort/issues/57) remains open. Other AI inputs, AI model/target-position links, battle-model inputs and remaining room readiness/engagement values still need ownership. Remaining producer-time and mutating roster consumers need checked bindings. Primary post-callback mutation and navigation-override allocation lifetimes also need completion. The planner still publishes temporary buffers globally and modifies live simulated stats.

## Next

Own AI model, linked-position/tile and battle-model inputs and adopt them in real queries. Preserve each source, signed fields and same-frame visibility after actual producers. Complete the remaining AI projections and checked primary/override mutation lifetimes, including store/callback/reload synchronization, without resetting unrelated query work or snapshots. Do not shallow-copy pointer-bearing AI state or the room's engaged-list pointers.

Isolate planner simulation and its actual preview/hit-calculation consumers, then finish complete producer-to-cleanup acceptance and exact-revision CI. Publish verified milestones without treating them as completion. The owner-authorized endpoint is #57 closure; do not start the next issue without further authorization.

## Open limits

Complete frame/navigation/planning ownership and final complete-context controller/reset acceptance remain under [#57](https://github.com/JEschete/VS-NativePort/issues/57). Caller-named or unowned sources must remain valid during capture; these milestones do not retire every raw actor producer. Other action families retain their explicit compatibility route. Equipment/asset and effect retirement remain under [#58](https://github.com/JEschete/VS-NativePort/issues/58) and [#61](https://github.com/JEschete/VS-NativePort/issues/61); this is not full combat or M8 completion.

Unchanged image-conversion test tidy findings remain separately tracked in [#531](https://github.com/JEschete/VS-NativePort/issues/531); no quality baseline was refreshed.

The latest [controlled controller comparison](https://github.com/JEschete/VS-NativePort/issues/57#issuecomment-7249512827) verifies the preceding roster milestone, not the subsequent scalar-input revision. Current controller acceptance remains part of the remaining integration. Comparisons use the opt-in stepped AI budget and recorded dialogue edges with physical input disabled. Default wall-clock runs are not asserted deterministic, and accelerated captures do not certify real-time audio quality. The [cross-region script-offset diagnostic](https://github.com/JEschete/VS-NativePort/issues/59#issuecomment-7238503115) remains separate.

Keep `resources\rood-reverse` read-only and disc-derived captures, data, dumps and BIOS files out of commits or issue attachments. Evidence remains on the issues, not in this handoff.
