# Current Handoff

## Current state

Source revision `d201df63139223902834d161ca4725f86b99a8a5` gives partial decisions an owned player battle position, independent of slot-model height and AI height inputs. Native capture uses the original expected body rather than mutable actor/model mirrors and needs only a `ModelInstance`. [#57](https://github.com/JEschete/VS-NativePort/issues/57) records verification and remaining acceptance.

Installed query inputs ignore replaced compatibility mirrors and retain allocation/component identities. Pending allocations reserve their model, AI and target slots against foreign rows. Their own model records may publish before actor installation and retain native lifetime ownership; pending actors do not yet become perception targets. Model-table publication still supplies that availability boundary. Perception preserves native roster order and refuses a retired successor instead of silently truncating the list.

Roster snapshots separate numeric order/command inputs from mutation bindings. Live perception retains membership and battle bindings before callbacks, uses installed slots rather than mutable header IDs, and checks original actor generations and expected stats on reload/store. Primary AI and battle bindings retain their entry room epoch even when the frame is replaced.

Movement, decision, execution, command and perception retain the supplied primary source. AI/override generations reject parent replacement, detachment and same-address reuse; overrides retire before free and on session invalidation. Source-only capture can use retained room inputs, but mutation/publication require the captured room to remain current. Caller-managed storage must live until return.

Primary flags/facing check the supplied source's expected body while preserving twelve-byte flag prefixes and bare model instances. Perception captures model, position and tile links independently on demand and invalidates them after callbacks; command gates avoid unused pointers. Boss root-key access requires the checked model binding.

Frames own bounded actor order, command states, AI dimensions, staged positions and distance rows. AI geometry, named links, seventeen slot models and battle models remain distinct. Flight obstacles use captured AI geometry; area turns use captured named positions. Model errors do not invalidate independent links. Command, planner-preparation and perception/decision distance producers refresh affected rows without rebinding owners or resetting work.

Owned room/navigation inputs include terrain flags/heights, bounded directions, bounds/ceiling/contact values, routes/steps/gates, eight waypoints, four patrol rows and platform poses/bounce/target/dwell values. Distinct capacities and deferred errors remain intact. Contact/reservation producers refresh their own inputs. Path/decision callbacks receive operation-local work; the room retains continuation only, retirement rejects stale work/RNG publication, and cache entry restarts movement RNG without resetting budget/probes.

Target perception owns models, poses, shapes, grids and occluders. Movement, motion, death settling, shadows, platforms and gimmicks use local collision inputs/work; old probe/support globals and mappings are retired. The [#55 actor ownership handoff](https://github.com/JEschete/VS-NativePort/issues/55#issuecomment-7235106314) and adopted normal single-hit physical action 1 path in [#56](https://github.com/JEschete/VS-NativePort/issues/56#issuecomment-7239339298) remain complete.

## Work in progress

[#57](https://github.com/JEschete/VS-NativePort/issues/57) remains open:

- Linked HP/stats, other-AI and room readiness/engagement inputs still need ownership adoption. Remaining mutating roster consumers need checked bindings.
- Planner execution publishes temporary buffers globally and modifies live simulated stats. Local storage plus global pointer publication is not independent simulation.
- Complete producer-to-consumer-to-cleanup acceptance, including independent/interleaved and repeated-entry paths, is not yet established for the remaining slice.

## Next

Finish the remaining frame/actor/room inputs and their real consumers, starting with checked primary stats and linked battle actors. Preserve direct stats, linked stats, primary AI models, battle models, slot models and named links as distinct inputs. Refresh only at actual producers without resetting unrelated inputs/work; perception's callback-interval invalidation is not a general frame refresh contract. Keep its HP read demand-gated by the applicable alert rules.

Isolate planner simulation and its real preview, hit-calculation, readiness and enumeration consumers. Preserve fresh-per-pass roster timing, RNG and callbacks. Do not shallow-copy pointer-bearing AI state/engaged links or replace global publication with another temporary-global swap.

Verify full acceptance in Debug/Release and exact-revision CI. Publish verified milestones without treating them as completion. The owner-authorized endpoint is #57 closure.

## Open limits

This milestone does not establish migration of every reader, producer or planner consumer. Model-publication bookkeeping and the older compatibility resolvers remain for other paths.

The latest controlled controller comparison passes. The previously observed [cross-region script-offset diagnostic](https://github.com/JEschete/VS-NativePort/issues/59#issuecomment-7238503115) remains open and is not repaired by this change. Retain that field and the strict comparison. Controller comparisons use opt-in stepped AI budgets and recorded dialogue edges with physical input disabled; default wall-clock determinism and accelerated audio fidelity remain uncertified.

Other action families retain their compatibility route. Equipment/assets and effect retirement remain under [#58](https://github.com/JEschete/VS-NativePort/issues/58) and [#61](https://github.com/JEschete/VS-NativePort/issues/61); this is not full combat or M8 completion. Unchanged image-conversion test tidy findings remain tracked in [#531](https://github.com/JEschete/VS-NativePort/issues/531); no quality baseline was refreshed.

Keep `resources\rood-reverse` read-only and disc-derived captures, data, dumps and BIOS files out of commits or issue attachments. Evidence remains on the issues, not in this handoff.
