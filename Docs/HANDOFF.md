# Current Handoff

## Current state

Source revision `84f0058b02a3f245050db748e7c3727c9376798b` retains canonical roster sources through live perception. [#57](https://github.com/JEschete/VS-NativePort/issues/57) records verification and remaining acceptance.

Roster snapshots separate numeric order/command inputs from mutation bindings. Perception retains membership and battle bindings before callbacks, uses installed slots rather than mutable header IDs, and checks original actor generations and expected stats on reload/store. Roster capture resolves native allocations independently of compatibility mirrors and reserves unpublished slots against foreign mirrors. Primary AI and battle bindings retain the entry room epoch even if the frame is replaced.

Movement, decision, execution, command and perception retain the supplied primary source. AI/override generations reject parent replacement, detachment and same-address reuse; overrides retire before free and on session invalidation. Source-only capture can use retained room inputs, but mutation/publication require the captured room to remain current. Caller-managed storage must live until return.

Primary flags/facing check the supplied source's expected body while preserving twelve-byte flag prefixes and bare model instances. Perception captures model, position and tile links independently on demand and invalidates them after callbacks; command gates avoid unused pointers. Boss root-key access also requires the checked model binding.

Frames own bounded actor order, command states, AI dimensions, staged positions and distance rows. AI geometry, named links, seventeen slot models and battle models remain distinct. Flight obstacles use captured AI geometry; area turns use captured named positions. Model errors do not invalidate independent links. Collision and frame model capture share expected body/second-body bindings. Command, planner-preparation and perception/decision distance producers refresh affected rows without rebinding owners or resetting work.

Owned room/navigation inputs include terrain flags/heights, bounded directions, bounds/ceiling/contact values, routes/steps/gates, eight waypoints, four patrol rows and platform poses/bounce/target/dwell values. Distinct capacities and deferred errors remain intact. Contact/reservation producers refresh their own inputs. Path/decision callbacks receive operation-local work; the room retains continuation only, retirement rejects stale work/RNG publication, and cache entry restarts movement RNG without resetting budget/probes.

Target perception owns models, poses, shapes, grids and occluders ([perception](https://github.com/JEschete/VS-NativePort/issues/57#issuecomment-7246109038)). Movement, motion, death settling, shadows, platforms and gimmicks use local collision inputs/work; old probe/support globals and mappings are retired ([movement](https://github.com/JEschete/VS-NativePort/issues/57#issuecomment-7245621635)). Broader source-producer adoption remains below.

The [#55 actor ownership handoff](https://github.com/JEschete/VS-NativePort/issues/55#issuecomment-7235106314) and adopted normal single-hit physical action 1 path in [#56](https://github.com/JEschete/VS-NativePort/issues/56#issuecomment-7239339298) remain complete.

## Work in progress

[#57](https://github.com/JEschete/VS-NativePort/issues/57) remains open:

- Frame AI capture, shared model-binding capture, collision binding validation and target-perception producers still use older mirror-sensitive identity/resolution paths. The new allocation/source APIs have not yet been adopted throughout these paths.
- Battle-model, linked HP/stats, other-AI and room readiness/engagement inputs still need ownership adoption. Remaining mutating roster consumers need checked bindings.
- The planner publishes temporary buffers globally and modifies live simulated stats. Local storage plus global pointer publication is not independent simulation.

## Next

Adopt authoritative native sources in the remaining capture/validation paths, including pending reservations, with real-consumer mirror, identity and retirement tests. Then finish remaining room/actor inputs and mutating consumers. Preserve primary AI models, battle models, slot models and named links as distinct inputs. Refresh geometry only at actual producers without resetting other inputs/work; perception's callback-interval invalidation is not a general frame refresh contract.

Isolate planner simulation and its real preview, hit-calculation, readiness and enumeration consumers. Preserve fresh-per-pass roster timing, RNG and callbacks. Do not shallow-copy pointer-bearing AI state/engaged links or replace global publication with another temporary-global swap.

Verify complete producer-to-cleanup acceptance in both configurations and exact-revision CI. Publish verified milestones without treating them as completion. The owner-authorized endpoint is #57 closure.

## Open limits

Complete frame/navigation/planning ownership and final complete-context controller/reset acceptance remain under [#57](https://github.com/JEschete/VS-NativePort/issues/57). The roster milestone does not establish migration of every reader, producer or planner consumer.

Strict controller trace parity is not established: the known [cross-region script-offset diagnostic](https://github.com/JEschete/VS-NativePort/issues/59#issuecomment-7238503115) recurs in the latest comparison. Retain that field and report its discrepancy separately from the matching gameplay fields and captures; do not weaken the comparison or claim zero differing frames. Controller comparisons use opt-in stepped AI budgets and recorded dialogue edges with physical input disabled. Default wall-clock determinism and accelerated audio fidelity remain uncertified.

Other action families retain their compatibility route. Equipment/assets and effect retirement remain under [#58](https://github.com/JEschete/VS-NativePort/issues/58) and [#61](https://github.com/JEschete/VS-NativePort/issues/61); this is not full combat or M8 completion. Unchanged image-conversion test tidy findings remain separately tracked in [#531](https://github.com/JEschete/VS-NativePort/issues/531); no quality baseline was refreshed.

Keep `resources\rood-reverse` read-only and disc-derived captures, data, dumps and BIOS files out of commits or issue attachments. Evidence remains on the issues, not in this handoff.
