# Current Handoff

## Verified code revision

`f5b703331543158feebac51c17fd8d15b9591e20` on `main` contains the drop-scale
slice: exact catalog chances now reach live equipment rolls through native
actor-instance state without changing the fixed-size `ActorStats` record.

## Current state

The drop-scale controller replay reached and dismissed the one-item equipment
reward. #593 remains open for names longer than 24 bytes, dynamic actions per
part, and dynamic body-plan parts. See [#593](https://github.com/JEschete/VS-NativePort/issues/593)
for replay and validation evidence.

## Next ordered work

Continue #593 with long names, then dynamic actions per part, then dynamic
body-plan parts. After #593, continue with #604, then #520.

## Open limits

Do not close #593 until controller replays prove spawn, combat, kill, and drops
beyond every remaining limit.
