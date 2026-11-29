# Current Handoff

## Current state

Source revision `f6450dcf16e254d16d6bbbda1356944059e784e3` passes the action-result workspace explicitly through candidate evaluation/simulation and the high-level plan rebuild. Exact-head CI [46266530473](https://github.com/JEschete/VS-NativePort/actions/runs/46266530473) succeeded. Verification and remaining acceptance are recorded on [#57](https://github.com/JEschete/VS-NativePort/issues/57#issuecomment-7256434362); keep #57 open.

On the current slice, Debug and Release `[ai][planning]` each pass 216 cases and 190,028 assertions; `[ai][planning][candidate-evaluation-live]` each pass 7 cases and 540 assertions. The source-contract test passes 227 tests. Scoped C++ quality/tidy reports 12 existing findings and 0 new; scoped Python quality reports 0 findings and 0 new. Earlier `[ai]` suites passed 1,135 cases and 3,191,869 assertions per configuration on revision `e2f54ca81`.

Earlier #57 work remains: frame-owned engaged-list links use actor IDs and validate membership before publication; frame-driven joins, perception unlink, engagement animation, room readiness, scheduler/perception inputs, special-actor identities, and engagement values use captured inputs and checked bindings. Frames own bounded actor order, command state, AI dimensions, staged positions and distance rows. Target perception owns models, poses, shapes, grids and occluders. Movement, motion, death settling, shadows, platforms and gimmicks use local collision inputs/work; retired probe/support globals remain retired.

## Work in progress

[#57](https://github.com/JEschete/VS-NativePort/issues/57) remains open:

- Non-result planner arrays and stats snapshots still use global bindings; the high-level rebuild continues to bind those arrays for legacy helpers. Simulation still mutates live actor stats.
- Other-AI and decision/planner stats inputs, remaining preview/hit/readiness consumers, cleanup paths and mutating roster consumers still need explicit ownership and bindings.
- Complete producer-to-consumer-to-reset/cleanup verification, including independent/interleaved queries and repeated entry, remains outstanding.
- Controller-driven movement/target/damage evidence is required before closure.

CI for `147bc4728` caught an outdated source-contract assertion after the frame-aware call gained an explicit result-workspace parameter. The test was corrected in `f6450dcf1`; its exact-head CI is green.

## Next

1. Continue #57 only; trace the remaining planner-array/stat-snapshot producers, readers, preview/hit/readiness consumers and cleanup.
2. Remove temporary-global publication for the remaining planner arrays, then isolate live-stat simulation with independent inputs/outputs while preserving roster timing, RNG and callbacks.
3. Migrate remaining AI readers and mutating roster consumers through checked room and actor-generation bindings.
4. Verify interleaved, failure, reset and repeated-entry paths in Debug and Release, then gather genuine controller-driven movement/target/damage evidence.
5. Post new evidence on #57 and close only after all acceptance criteria pass. Do not proceed to #58 first.

## Open limits

The latest controlled replay completed without engine errors and its captures and non-offset frame fields agree, but strict comparison still differs only on the previously observed [cross-region script-offset diagnostic](https://github.com/JEschete/VS-NativePort/issues/59#issuecomment-7238503115). This is not a VM-execution failure or a passing strict comparison. Retain the field and gate; do not repeat a run seeking a favorable allocation layout. Controller comparisons use opt-in stepped AI budgets and recorded dialogue edges with physical input disabled; default wall-clock determinism and accelerated audio fidelity remain uncertified.

The adopted action path remains limited to normal single-hit physical action 1; other action families retain their compatibility route. Equipment/assets and effect retirement remain under [#58](https://github.com/JEschete/VS-NativePort/issues/58) and [#61](https://github.com/JEschete/VS-NativePort/issues/61); this is not full combat or M8 completion. Unchanged image-conversion test tidy findings remain tracked in [#531](https://github.com/JEschete/VS-NativePort/issues/531); no quality baseline was refreshed.

Keep `resources\rood-reverse` read-only and disc-derived captures, data, dumps and BIOS files out of commits or issue attachments. Evidence remains on the issues, not in this handoff.
