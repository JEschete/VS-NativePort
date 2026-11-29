# Current Handoff

## Current state

Source revision `0d3b14609e995f651be7fb245ee01e35433fe14d` adds frame-owned engaged-list links as actor IDs rather than copying the room's pointer links. Frame-driven joins, perception unlink, and engagement animation resolve and publish through current room, AI-state, and battle-actor bindings; stale captured lists are checked before mutation, and the older pointer-table adapter remains for cleanup and compatibility callers. [#57](https://github.com/JEschete/VS-NativePort/issues/57) remains open.

Debug and Release `[ai],[engagement]` each pass 539 assertions in 43 test cases. Scoped tidy reports 12 existing findings and 0 new; source quality reports 0 findings and 0 new. Exact-head CI for this revision and a new regression/replay pass are still pending; these focused results do not complete issue acceptance.

Prior adopted work remains: room readiness/action delay and scheduler/perception inputs; candidate-engagement state; special-actor identities; and engagement mask/count/limit/approach values. Captured models and roster bindings retain actor generations, expected stats/components, and the room epoch. Perception retains membership and battle bindings across callbacks and reloads original actors rather than mutable slot occupants.

Frames own bounded actor order, command states/flags, AI dimensions, staged positions and distance rows. Target perception owns models, poses, shapes, grids and occluders. Movement, motion, death settling, shadows, platforms and gimmicks use local collision inputs/work; the retired probe/support globals remain retired. The [#55 actor ownership handoff](https://github.com/JEschete/VS-NativePort/issues/55#issuecomment-7235106314) and adopted normal single-hit physical action 1 path in [#56](https://github.com/JEschete/VS-NativePort/issues/56#issuecomment-7239339298) remain complete.

## Work in progress

[#57](https://github.com/JEschete/VS-NativePort/issues/57) remains open:

- The frame-driven engaged-list slice now captures links as IDs and validates list/member links before publication. Cleanup and other legacy callers still use pointer-table adapters; cleanup-side special-actor consumers, other-AI inputs, decision/planner stats readers, and mutating roster consumers still need explicit ownership/bindings.
- Planner execution still publishes temporary buffers globally and modifies live simulated stats. Local storage plus global pointer publication is not independent simulation.
- Complete producer-to-consumer-to-cleanup acceptance, including independent/interleaved and repeated-entry paths, remains unestablished. Controller-driven movement/target/damage evidence is also still required.

## Next

1. Check exact-head CI for `0ad2aedb9198ddd4b0a14a9a6efb40adb4734623`; post the focused tests, quality results, and CI link on #57 once CI succeeds.
2. Continue migrating cleanup and other remaining engaged-list consumers with checked room and actor-generation bindings. Do not copy pointer-bearing AI state or list links into a frame.
3. Capture remaining other-AI and decision/planner inputs at their actual producers; refresh only related fields and preserve independent state.
4. Isolate planner simulation and its preview, hit-calculation, readiness, and enumeration consumers without temporary-global swaps; preserve fresh-per-pass roster timing, RNG, and callbacks.
5. Verify the complete acceptance in Debug and Release, including lifecycle/reset/repeated-entry paths and genuine controller-driven evidence, before closing #57. Do not proceed to #58 first.

## Open limits

The latest controlled replay completed without engine errors and its captures and non-offset frame fields agree, but strict comparison still differs only on the previously observed [cross-region script-offset diagnostic](https://github.com/JEschete/VS-NativePort/issues/59#issuecomment-7238503115). This is not a VM-execution failure or a passing strict comparison. Retain the field and gate; do not repeat a run seeking a favorable allocation layout. Controller comparisons use opt-in stepped AI budgets and recorded dialogue edges with physical input disabled; default wall-clock determinism and accelerated audio fidelity remain uncertified.

Other action families retain their compatibility route. Equipment/assets and effect retirement remain under [#58](https://github.com/JEschete/VS-NativePort/issues/58) and [#61](https://github.com/JEschete/VS-NativePort/issues/61); this is not full combat or M8 completion. Unchanged image-conversion test tidy findings remain tracked in [#531](https://github.com/JEschete/VS-NativePort/issues/531); no quality baseline was refreshed.

Keep `resources\rood-reverse` read-only and disc-derived captures, data, dumps and BIOS files out of commits or issue attachments. Evidence remains on the issues, not in this handoff.
