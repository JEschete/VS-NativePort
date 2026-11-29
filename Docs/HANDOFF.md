# Current Handoff

## Current state

Source revision `5db3250229084404b51bcfceb300aa213882ba6c` passes exact-head CI [46309663559](https://github.com/JEschete/VS-NativePort/actions/runs/46309663559). Planner result, candidate-pass, exclusion, fallback and stats-snapshot storage now flow through the call-local `PlanningWorkspace` in the high-level rebuild. Legacy module entrypoints retain their compatibility globals. Progress and validation are recorded on [#57](https://github.com/JEschete/VS-NativePort/issues/57#issuecomment-7262551621); keep #57 open.

Debug and Release `[ai][planning]` each pass 219 cases / 190,071 assertions. After the final test adjustment, Debug and Release `[actor-plan-live]` each pass 9 cases / 107 assertions. `python tools\port\test_encounter_fixups.py` passes 227 tests; `python tools\ledger\gates.py --check` reports 0 violations. Scoped C++ quality/tidy reports 12 existing findings and 0 new.

Earlier #57 work remains: frame-owned engaged-list links use actor IDs and validate membership before publication; frame-driven joins, perception unlink, engagement animation, room readiness, scheduler/perception inputs, special-actor identities, and engagement values use captured inputs and checked bindings. Frames own bounded actor order, command state, AI dimensions, staged positions and distance rows. Target perception owns models, poses, shapes, grids and occluders. Movement, motion, death settling, shadows, platforms and gimmicks use local collision inputs/work; retired probe/support globals remain retired.

## Work in progress

[#57](https://github.com/JEschete/VS-NativePort/issues/57) remains open:

- The high-level planner no longer publishes its non-result arrays or stats snapshot through globals, and explicit-workspace tests cover null legacy bindings, failure/retry, repeated entry and two overlapping snapshots.
- Planning simulation still temporarily writes projected stats into live actor records before restoring them. Other-AI and decision/planner stats inputs, remaining preview/hit/readiness consumers, cleanup paths and mutating roster consumers still need explicit ownership and bindings.
- Complete producer-to-consumer-to-reset/cleanup verification, including interleaved queries and repeated entry, remains outstanding.
- Controller-driven movement/target/damage evidence is required before closure.

The initial `63f5a157e` quality run exposed behavior-ledger references tied to three test names. Those names were restored in `5db325022`; the exact-head source-quality workflow passes.

## Next

1. Continue #57 only; first remove live actor-stat mutation from the explicit planning simulation path while preserving its projected-state results.
2. Trace and migrate remaining AI readers, preview/hit/readiness consumers and mutating roster consumers through checked room and actor-generation bindings.
3. Verify interleaved, failure, reset and repeated-entry paths in Debug and Release across the selected producer/consumer/cleanup slice.
4. Gather genuine controller-driven movement/target/damage evidence; post it on #57 and close only when every acceptance criterion is verified. Do not proceed to #58 first.

## Open limits

The latest controlled replay completed without engine errors and its captures and non-offset frame fields agree, but strict comparison still differs only on the previously observed [cross-region script-offset diagnostic](https://github.com/JEschete/VS-NativePort/issues/59#issuecomment-7238503115). This is not a VM-execution failure or a passing strict comparison. Retain the field and gate; do not repeat a run seeking a favorable allocation layout. Controller comparisons use opt-in stepped AI budgets and recorded dialogue edges with physical input disabled; default wall-clock determinism and accelerated audio fidelity remain uncertified.

The adopted action path remains limited to normal single-hit physical action 1; other action families retain their compatibility route. Equipment/assets and effect retirement remain under [#58](https://github.com/JEschete/VS-NativePort/issues/58) and [#61](https://github.com/JEschete/VS-NativePort/issues/61); this is not full combat or M8 completion. Unchanged image-conversion test tidy findings remain tracked in [#531](https://github.com/JEschete/VS-NativePort/issues/531); no quality baseline was refreshed.

Keep `resources\rood-reverse` read-only and disc-derived captures, data, dumps and BIOS files out of commits or issue attachments. Evidence remains on the issues, not in this handoff.
