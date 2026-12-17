# Current Handoff

## Verified code revision

`fb0eb5896ef5d702d7183591994173f16eccbbd7` on `main` contains the
long-enemy-name slice. Names are dynamically encoded and retained per actor;
live target and actor-switching labels read the actor-owned display name.
Focused tests and scoped quality checks pass.

## Current state

#593 remains open. The implementation is integrated, but the long-name
controller replay is unverified. The saved replay catalog still reported
`Mandel`; its active layer configuration did not include the long-name layer.
An attempt to load the corrected catalog was stopped as memory approached 1 GiB
without completing data load. Do not count those runs as long-name gameplay
proof. See [#593](https://github.com/JEschete/VS-NativePort/issues/593).

## Next ordered work

Obtain bounded, valid controller replay evidence for the long-name enemy, then
lift the per-part action limit and body-plan part limit. After #593, continue
with #604, then #520.

## Open limits

Do not close #593 until every lifted limit has controller replay evidence for
spawn, combat, kill and drops, and the remaining refusals are actionable.
