# Current Handoff

## Current state

Source revision `3bf0af2eb2b8dc3376c2e232989959875a7e968d` owns navigation platform inputs. [#57](https://github.com/JEschete/VS-NativePort/issues/57) records this milestone's verification. The [room/routing controller comparison](https://github.com/JEschete/VS-NativePort/issues/57#issuecomment-7248595133) is prior evidence, not a fresh replay of this slice.

Frames own room bounds/flight-ceiling/contact values, decoded area routes, route-step codes, gate ends, eight room waypoints and four patrol rows, alongside tile flags, special heights and bounded direction payloads. They also own platform poses/bounce offsets and target/dwell results. Real ground, flight, area-route, waypoint, patrol and pursuit callers read those captures. The raw frame room and auxiliary pointers are gone; checked room mutation bindings are separate.

Platform capture reuses the bounded field importer and existing target/dwell rules. General collection and target queries retain the bounce-table-sized limit (1304); dwell and route-link queries retain four, and the separate live route-availability producer retains thirteen. Malformed platform inputs retain a deferred error rather than breaking unrelated capture. Geometry-only input construction remains valid. Native pursuit no longer needs the old global platform binding.

Contact producers merge with current live writes, then refresh only their own room projection. Reservation release also refreshes that frame's flags. Other frames retain their inputs. These refreshes preserve temporary direction edits and RNG/probe work. The gap after the eight room waypoints is not extra waypoint storage.

Native AI callers pass operation-local work through path and decision callbacks. The room retains only continuation values; retirement rejects stale work/RNG publication, and captured AI bindings reject same-address component replacement. Cache entry restarts movement RNG while preserving budget/probe continuation; capture alone does not restart it.

The real target query owns models, poses, shapes, grids and ordered occluders, using published expected components and stable identities ([perception](https://github.com/JEschete/VS-NativePort/issues/57#issuecomment-7246109038)). Movement, motion, death settling, shadows, platforms and gimmicks carry operation-local collision inputs/work; old probe/support globals and mappings are retired. Captured geometry survives teardown, while live stores check room/actor generations ([movement](https://github.com/JEschete/VS-NativePort/issues/57#issuecomment-7245621635)).

The [#55 actor ownership handoff](https://github.com/JEschete/VS-NativePort/issues/55#issuecomment-7235106314) and the adopted normal single-hit physical action 1 path in [#56](https://github.com/JEschete/VS-NativePort/issues/56#issuecomment-7239339298) remain complete.

## Work in progress

[#57](https://github.com/JEschete/VS-NativePort/issues/57) remains open. Navigation model/AI/roster projections and other global room readiness/engagement inputs remain unfinished. Primary post-callback mutation and navigation-override allocation lifetimes also need completion. The planner still publishes temporary buffers globally and modifies live simulated stats.

## Next

Own the remaining navigation actor/model/roster inputs, using published expected components and preserving source ordering and lazy/refusal behavior. Keep the slot model, AI model and AI target-position sources distinct. Keep read-only projections separate from generation-checked mutation bindings. Preserve store/callback/reload synchronization and refresh affected inputs after immediate producers without erasing query-local work. Do not shallow-copy pointer-bearing AI state or the room's engaged-list pointers.

Then finish primary/override lifetime handling and isolate planner simulation plus its actual preview/hit-calculation consumers. Publish verified milestones and continue through complete producer-to-cleanup acceptance and exact-revision CI. The owner-authorized endpoint is #57 closure; do not start the next issue without further authorization.

## Open limits

Complete frame/navigation/planning ownership and final complete-context controller/reset acceptance remain under [#57](https://github.com/JEschete/VS-NativePort/issues/57). Caller-named or unowned sources must remain valid during capture; these milestones do not retire every raw actor producer. Other action families retain their explicit compatibility route. Equipment/asset and effect retirement remain under [#58](https://github.com/JEschete/VS-NativePort/issues/58) and [#61](https://github.com/JEschete/VS-NativePort/issues/61); this is not full combat or M8 completion.

Unchanged image-conversion test tidy findings remain separately tracked in [#531](https://github.com/JEschete/VS-NativePort/issues/531); no quality baseline was refreshed.

Controlled comparisons use the opt-in stepped AI budget and recorded dialogue edges with physical input disabled. Default wall-clock runs are not asserted deterministic, and accelerated captures do not certify real-time audio quality. The [cross-region script-offset diagnostic](https://github.com/JEschete/VS-NativePort/issues/59#issuecomment-7238503115) remains separate.

Keep `resources\rood-reverse` read-only and disc-derived captures, data, dumps and BIOS files out of commits or issue attachments. Evidence remains on the issues, not in this handoff.
