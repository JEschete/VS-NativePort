# Current Handoff

## Code checkpoint

`3aeb506a1` on `main` owns variable-sized enemy body state, preserves full limb
and action indices through AI, and retains all part HP values in room/native
save snapshots. Actor allocations retain their storage base and typed
destructor. Planning snapshots copy owned values rather than object bytes.
Evidence belongs on [#593](https://github.com/JEschete/VS-NativePort/issues/593).

## Current work

Work only on #593. Stop after it closes; do not continue to another issue.

Core storage and synthetic integration are verified, not gameplay beyond six
parts. `BuildLiveEnemyTemplate` deliberately refuses non-six-part spawning
until the remaining consumers are integrated. Keep this temporary gate until
combat, targeting and menus can use the additional parts safely.

## Next step

Replace fixed-six hit/result, damage, injury/status and preview consumers,
then expose authored part anchors/names in targeting and status/equipment
menus. Verify targeting and damaging an extra part, its action execution and
drops, and persistence. Remove the live gate only with those consumers ready.

## Open limits

#593 remains open. The extra-action implementation has focused integration
coverage but no accepted controller replay. Earlier long-name runs did not
load the intended layer; high-speed snapshots did not establish movement.
Validate the active layer and actual behavior instead of reusing those runs.

Closure still requires controller-driven spawn, combat, kill and drops beyond
every lifted limit, exact original values, actionable remaining refusals and
successful CI on the pushed closing revision.
