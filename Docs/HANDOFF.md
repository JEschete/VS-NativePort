# Current Handoff

## Current state

Published revision `22c8ff1a92f82bafa9a8a7739ba1b0c78775196f` includes owned target-perception inputs and the corrected source-adaptation guard. The real target query owns copied models, poses, shapes, grids and ordered occluders; published actors use retained components and stable identities rather than foreign mirrors. [Perception checkpoint and remaining limits](https://github.com/JEschete/VS-NativePort/issues/57#issuecomment-7246109038) are recorded on #57.

Movement, motion, death settling, shadows, platforms and gimmicks carry operation-local collision inputs/work; the old probe/support globals and module mappings are retired. Segment inputs remain owned. Captured read-only geometry survives source changes and teardown, while live stores check room/actor generations. [Movement checkpoint](https://github.com/JEschete/VS-NativePort/issues/57#issuecomment-7245621635) records its adopted scope.

The adopted normal single-hit physical action 1 path in [#56](https://github.com/JEschete/VS-NativePort/issues/56) is complete. Controller and AI producers use owned combat inputs/results, generation-qualified delayed impacts and separate presentation consumers. [Acceptance evidence](https://github.com/JEschete/VS-NativePort/issues/56#issuecomment-7239339298) records that closure.

The [#55 actor ownership handoff](https://github.com/JEschete/VS-NativePort/issues/55#issuecomment-7235106314) remains complete. Combat reads and commits expected actor components rather than adopting replaceable borrowed bindings.

## Work in progress

[#57](https://github.com/JEschete/VS-NativePort/issues/57) remains open. The next slice is explicit frame/navigation ownership. The wider actor-perception/navigation frame still uses singleton inputs/work, and the planner still publishes temporary buffers globally and modifies live simulated stats. The movement budget tick is an RNG input; frame/probe continuation cannot be replaced with fresh-zeroed state without preserving its source sequencing.

## Next

Thread explicit frame/navigation inputs, query work and RNG/budget state through real callers and their path/decision callbacks, with native room continuation and checked mutation lifetimes. Preserve source ordering and store/callback/reload synchronization, then isolate planner simulation and its consumers. Publish verified milestones and continue through #57's complete producer-to-cleanup acceptance and exact-revision CI. The owner-authorized endpoint is #57 closure; do not start the next issue without further authorization.

## Open limits

Other action families retain their explicit compatibility route. Independent frame/navigation/planning ownership and final complete-context controller/reset acceptance remain open under [#57](https://github.com/JEschete/VS-NativePort/issues/57). No fresh controller run yet exercises the perception revision. Caller-named or unowned inputs require their caller's lifetime during capture; these milestones do not retire every raw actor producer. Equipment/asset and effect ownership retirement remains under [#58](https://github.com/JEschete/VS-NativePort/issues/58) and [#61](https://github.com/JEschete/VS-NativePort/issues/61); this is not full combat or M8 completion.

Unchanged image-conversion test tidy findings discovered by the expanded header scan are tracked separately in [#531](https://github.com/JEschete/VS-NativePort/issues/531); no quality baseline was refreshed.

Controlled comparisons use the opt-in stepped AI budget. Default wall-clock runs are not asserted deterministic, and accelerated captures do not certify real-time audio quality. The [cross-region script-offset diagnostic](https://github.com/JEschete/VS-NativePort/issues/59#issuecomment-7238503115) remains separate from combat behavior.

Keep `resources\rood-reverse` read-only and disc-derived captures, data, dumps and BIOS files out of commits or issue attachments. Evidence remains on the issues, not in this handoff.
