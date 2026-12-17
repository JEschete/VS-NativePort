# Current Handoff

## Verified code revision

`64a6c56e61fbe2283c3122eced7f8a00522e5fd2` on `main` contains the #593
HP/MP and STR/INT/AGI widening slice. Focused Debug and Release tests and the
stats combat replay pass locally. #593 remains open until all inherited limits
and their required controller replays are verified.

## Current state

The exact-revision Source Quality run failed because 39 behavior-ledger test
references still used names changed by the stats widening. Sixteen
verification records now reference the current tests; `gates.py --check`
passes locally. The ledger repair still needs to be pushed and its exact CI
confirmed. See [#593](https://github.com/JEschete/VS-NativePort/issues/593).

## Next ordered work

Continue #593 in its established order: speeds, drop-chance scale, names
longer than 24 bytes, dynamic actions per part, then dynamic parts per body
plan. Trace every movement and AI consumer before widening speeds. After #593,
continue with #604, then #520.

## Open limits

- Enemy speed fields and movement/AI consumers still have inherited limits.
- Drop-chance scale, names longer than 24 bytes, actions per part and parts per
  body plan remain open under #593.
- The required controller replays for every lifted limit remain acceptance
  gates; do not close #593 on catalog or unit-test evidence alone.
