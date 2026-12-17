# Current Handoff

## Verified code revision

`9dce02bde` on `main` carries native action indices through live AI planning,
candidate selection, queued commands and presentation. Candidate replacement,
command replacement and actor retirement clear retained selections. It also
restores the signed vertical-step packing changed by the speed-widening slice.
Evidence belongs on [#593](https://github.com/JEschete/VS-NativePort/issues/593).

## Current work

Work only on #593. The owner directed that work stop after this issue closes,
without continuing to another issue.

The remaining structural change is variable-size enemy body plans. Templates,
live limb state, damage/result projections, AI, targeting, equipment, room
memory and persistence still contain six-part assumptions. Replace these
consistently; accepting a seventh catalog row alone is not completion.

## Next step

Implement and test variable body-part counts, including targeting and damaging
an additional part, its action selection and drops, and save/room-memory
round-trips. Then complete controller-driven acceptance for every lifted limit.

## Open limits

#593 is not ready to close. The action implementation has focused integration
coverage but no accepted controller replay. The previous long-name runs did
not load the intended layer. High-speed snapshots alone do not prove movement.
Validate the active layer and actual behavior rather than reusing those runs
as evidence.

Retain the acceptance requirement for spawn, combat, kill and drops beyond
each lifted limit, exact original values, actionable remaining refusals and
successful CI on the pushed closing revision.
