# Current Handoff

## Code checkpoint

`0a2ef187e` on `main` carries variable body plans through native combat
results, damage, equipment wear, injury/status handling, regeneration and
AI result snapshots. Hit records own their limb results; action resolution
owns its armor-damage shares. The obsolete AI request-layout aliases and
shared fixed-size armor-damage binding are retired.

Evidence and remaining acceptance gates belong on
[#593](https://github.com/JEschete/VS-NativePort/issues/593).

## Current work

Work only on #593. Stop after it closes; do not continue to another issue.

The storage and combat-core checkpoints do not establish extra-part gameplay.
`BuildLiveEnemyTemplate` still deliberately refuses non-six-part spawning
until targeting, presentation and menus are integrated.

## Next step

Use authored part anchors and labels in targeting and presentation. Widen
target-preview limb indices and amounts, then expose all parts through
status/equipment navigation without changing the original six-part layout.
Verify selection, damage, extra-part actions, drops and persistence before
removing the live spawn gate.

## Open limits

#593 remains open. Its controller gates still require correctly layered
spawn/combat/kill/drop replays beyond every lifted limit. Earlier long-name
runs loaded the wrong layer; speed snapshots did not establish working
movement. Do not reuse those runs as acceptance evidence.

Variable actor and hit records contain owned C++ values. Reset, snapshot and
teardown paths must not treat them as byte layouts.
