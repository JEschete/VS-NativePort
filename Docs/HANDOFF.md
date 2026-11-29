# Current Handoff

## Current state

Source revision `4f7bf54490b153681b4aab501ce5429252bbc691` adopts checked primary AI model inputs. [#57](https://github.com/JEschete/VS-NativePort/issues/57) records verification and remaining acceptance.

Flight/wander flags and radial/approach facing values come from the supplied primary source, not a substituted cached AI row. Capture checks native body ownership while preserving twelve-byte flag prefixes and bare model instances. Perception captures model, position-link and tile-link values independently on demand; callbacks invalidate these private inputs. Command-gated paths do not consume unused pointers. Boss root-key reads and mutations require the checked model binding.

Source-only capture validates the AI component and override allocation without requiring a mutable room. A valid caller-managed source can query retained room inputs; its storage must remain alive until return. Mutation and publication still require the captured room to be current.

Movement, decision, execution, command and perception adapters retain the source supplied at entry. Reloads and stores check room and AI component generations. Owner lookup includes pending native allocations. Production navigation overrides have separate allocation generations, retired before free and on session invalidation; parent replacement, detachment and same-address reuse cannot revive an old query.

Frames capture AI model geometry separately from named position/tile links, slot models and battle models. Flight obstacles use captured AI positions and dimensions; area turns use captured named positions. Owned model mismatches retain deferred errors without invalidating independent link queries.

Frames own bounded actor order and command-suspension values, AI dimensions, staged positions and distance rows. Installed identities remain separate from mutable header IDs. Command, perception/decision distance and planner-preparation producers refresh the affected actor without rebinding its owner, changing another frame or resetting work.

All seventeen model slots own position, tile, movement, facing and collision values, distinct from the sixteen AI slots. Collision and frame capture share published body/second-body bindings; missing owned bodies cannot borrow foreign mirrors.

Room inputs own bounds, ceiling/contact values, routes, route steps, gate ends, eight waypoints, four patrol rows, terrain flags/heights and bounded directions. Platform inputs own poses/bounce offsets and target/dwell results, preserving distinct capacities and deferred errors. Contact/reservation producers refresh affected inputs only; temporary directions, RNG and probe work remain independent.

Native AI callers pass operation-local work through path and decision callbacks. The room retains continuation values only. Retirement rejects stale work/RNG publication; cache entry restarts movement RNG while preserving budget/probe continuation.

Target perception owns models, poses, shapes, grids and ordered occluders through expected components and stable identities ([perception](https://github.com/JEschete/VS-NativePort/issues/57#issuecomment-7246109038)). Movement, motion, death settling, shadows, platforms and gimmicks use operation-local collision inputs/work; old probe/support globals and mappings are retired ([movement](https://github.com/JEschete/VS-NativePort/issues/57#issuecomment-7245621635)).

The [#55 actor ownership handoff](https://github.com/JEschete/VS-NativePort/issues/55#issuecomment-7235106314) and adopted normal single-hit physical action 1 path in [#56](https://github.com/JEschete/VS-NativePort/issues/56#issuecomment-7239339298) remain complete.

## Work in progress

[#57](https://github.com/JEschete/VS-NativePort/issues/57) remains open. Remaining battle-model, HP/stats, other-AI and room readiness/engagement inputs need ownership adoption. Producer-time and mutating roster consumers still need checked bindings. The planner publishes temporary buffers globally and modifies live simulated stats.

## Next

Finish remaining room/actor input adoption and producer bindings. Preserve the distinction between primary AI models, battle models, slot models and independent named links. Refresh geometry only where actual producers require same-frame visibility, without resetting unrelated inputs or work. Perception's private callback-interval invalidation does not establish a general frame geometry refresh contract.

Isolate planner simulation and its real preview, hit-calculation, readiness and enumeration consumers. Do not shallow-copy pointer-bearing AI state or engaged-list links, or substitute temporary-global swapping for independent query ownership.

Verify complete producer-to-cleanup acceptance in both configurations and exact-revision CI. Publish verified milestones without treating them as completion. The owner-authorized endpoint is #57 closure.

## Open limits

Complete frame/navigation/planning ownership and final complete-context controller/reset acceptance remain under [#57](https://github.com/JEschete/VS-NativePort/issues/57). Checked primary model inputs do not establish that all primary/battle readers and producers are migrated.

Strict controller trace parity is not established: the known [cross-region script-offset diagnostic](https://github.com/JEschete/VS-NativePort/issues/59#issuecomment-7238503115) recurs in the latest comparison. Retain that field and report its discrepancy separately from the matching gameplay fields and captures; do not weaken the comparison or claim zero differing frames. Controller comparisons use opt-in stepped AI budgets and recorded dialogue edges with physical input disabled. Default wall-clock determinism and accelerated audio fidelity remain uncertified.

Other action families retain their compatibility route. Equipment/assets and effect retirement remain under [#58](https://github.com/JEschete/VS-NativePort/issues/58) and [#61](https://github.com/JEschete/VS-NativePort/issues/61); this is not full combat or M8 completion. Unchanged image-conversion test tidy findings remain separately tracked in [#531](https://github.com/JEschete/VS-NativePort/issues/531); no quality baseline was refreshed.

Keep `resources\rood-reverse` read-only and disc-derived captures, data, dumps and BIOS files out of commits or issue attachments. Evidence remains on the issues, not in this handoff.
