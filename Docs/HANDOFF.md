# Current Handoff

## Current state

Published revision `b67a033451f61c0cd906d9b20b899e332f0ee292` includes the owned movement/collision implementation in `7a761529a4e0602364667cd0bc8558520fca6418` and its test-reference corrections. Movement, motion, death settling, shadows, platforms and gimmicks carry operation-local collision inputs/work; the old probe/support globals and module mappings are retired. Segment inputs remain owned. Read-only captured geometry survives source changes and teardown, while live stores check the captured room/actor generations. [Milestone evidence and remaining limits](https://github.com/JEschete/VS-NativePort/issues/57#issuecomment-7245621635) are recorded on #57.

The adopted normal single-hit physical action 1 path in [#56](https://github.com/JEschete/VS-NativePort/issues/56) is complete. Controller and AI producers use owned combat inputs/results, generation-qualified delayed impacts and separate presentation consumers. [Acceptance evidence](https://github.com/JEschete/VS-NativePort/issues/56#issuecomment-7239339298) records that closure.

The [#55 actor ownership handoff](https://github.com/JEschete/VS-NativePort/issues/55#issuecomment-7235106314) remains complete. Combat reads and commits expected actor components rather than adopting replaceable borrowed bindings.

## Work in progress

[#57](https://github.com/JEschete/VS-NativePort/issues/57) remains open. Unpublished work is adding owned target-perception input snapshots and their real caller adoption; it is not yet built or verified. The wider navigation/perception frame still uses singleton inputs/work, and the planner still publishes temporary buffers globally and modifies live simulated stats.

The renamed collision test's verification/static-inventory references are repaired in the published revision, with unchanged baseline outcomes; [#533](https://github.com/JEschete/VS-NativePort/issues/533) is closed.

## Next

Finish and verify target-perception ownership, then thread explicit frame/navigation inputs, query work, RNG/budget state and planner simulation through the remaining real callers. Preserve source ordering and store/callback/reload synchronization. Publish verified milestones and continue through #57's complete producer-to-cleanup acceptance and exact-revision CI. The owner-authorized endpoint is #57 closure; do not start the next issue without further authorization.

## Open limits

Other action families retain their explicit compatibility route. Independent frame/navigation/planning ownership and final complete-context controller/reset acceptance remain open under [#57](https://github.com/JEschete/VS-NativePort/issues/57). Caller-named or unowned records still require their caller's lifetime; the movement milestone does not retire every raw actor producer. Equipment/asset and effect ownership retirement remains under [#58](https://github.com/JEschete/VS-NativePort/issues/58) and [#61](https://github.com/JEschete/VS-NativePort/issues/61); this is not full combat or M8 completion.

Unchanged image-conversion test tidy findings discovered by the expanded header scan are tracked separately in [#531](https://github.com/JEschete/VS-NativePort/issues/531); no quality baseline was refreshed.

Controlled comparisons use the opt-in stepped AI budget. Default wall-clock runs are not asserted deterministic, and accelerated captures do not certify real-time audio quality. The [cross-region script-offset diagnostic](https://github.com/JEschete/VS-NativePort/issues/59#issuecomment-7238503115) remains separate from combat behavior.

Keep `resources\rood-reverse` read-only and disc-derived captures, data, dumps and BIOS files out of commits or issue attachments. Evidence remains on the issues, not in this handoff.
